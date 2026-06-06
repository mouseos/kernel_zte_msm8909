/* Lite-On LTR-559ALS Android / Linux Driver
 *
 * Copyright (C) 2013-2014 Lite-On Technology Corp (Singapore)
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 */
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/gfp.h>
#include <linux/gpio.h>
#include <linux/i2c.h>
#include <linux/init.h>
#include <linux/input.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/kernel.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/wakelock.h>
#include <linux/workqueue.h>
#include <linux/uaccess.h>
#include <asm/setup.h>
#include <linux/version.h>
#include <linux/sensors.h>
#include <linux/of_gpio.h>
#include <linux/regulator/consumer.h>
#include	<linux/proc_fs.h> // lijiangshuo add for proc info 20161012
#include "ltr559.h"

static struct ltr559_data *pdev_data; // just for regulator power set
struct ltr559_data *sensor_info;

static void ltr559_ps_power_on_calibration(struct ltr559_data *ltr559, int value);

static struct sensors_classdev sensors_light_cdev = {
	.name = "light",
	.vendor = "liteon",
	.version = 1,
	.handle = SENSORS_LIGHT_HANDLE,
	.type = SENSOR_TYPE_LIGHT,
	.max_range = "30000",
	.resolution = "0.0125",
	.sensor_power = "0.20",
	.min_delay = 1000, // in microseconds
	.fifo_reserved_event_count = 0,
	.fifo_max_event_count = 0,
	.enabled = 0,
	.delay_msec = 100,
	.sensors_enable = NULL,
	.sensors_poll_delay = NULL,
};

static struct sensors_classdev sensors_proximity_cdev = {
	.name = "proximity",
	.vendor = "liteon",
	.version = 1,
	.handle = SENSORS_PROXIMITY_HANDLE,
	.type = SENSOR_TYPE_PROXIMITY,
	.max_range = "5.0",
	.resolution = "5.0",
	.sensor_power = "3",
	.min_delay = 1000, // in microseconds
	.fifo_reserved_event_count = 0,
	.fifo_max_event_count = 0,
	.enabled = 0,
	.delay_msec = 100,
	.sensors_enable = NULL,
	.sensors_poll_delay = NULL,
	.flags = 3,
};

uint16_t lux_val_prev = 100;
uint8_t eqn_prev = 0;
uint8_t ratio_old;

/* lijiangshuo add 20161012 for proc system start */
static int chip_id = 0xff;
static struct proc_dir_entry *ltr559_info_proc_file;
/* lijiangshuo add 20161012 for proc system end */

static int ltr559_regulator_configure(struct ltr559_data *data, bool on)
{
	int rc;
	
	if (!on) {
		if (regulator_count_voltages(data->vdd) > 0)
			regulator_set_voltage(data->vdd, 0, ltr559_VDD_MAX_UV);
		regulator_put(data->vdd);

		if (regulator_count_voltages(data->vio) > 0)
			regulator_set_voltage(data->vio, 0, ltr559_VIO_MAX_UV);
		regulator_put(data->vio);
	} else {
		data->vdd = regulator_get(&data->i2c_client->dev, "vdd");
		if (IS_ERR(data->vdd)) {
			rc = PTR_ERR(data->vdd);
			dev_err(&data->i2c_client->dev, "Regulator get failed vdd rc=%d\n", rc);
			return rc;
		}

		if (regulator_count_voltages(data->vdd) > 0) {
			rc = regulator_set_voltage(data->vdd, ltr559_VDD_MIN_UV, ltr559_VDD_MAX_UV);
			if (rc) {
				dev_err(&data->i2c_client->dev, "Regulator set failed vdd rc=%d\n", rc);
				goto reg_vdd_put;
			}
		}

		data->vio = regulator_get(&data->i2c_client->dev, "vio");
		if (IS_ERR(data->vio)) {
			rc = PTR_ERR(data->vio);
			dev_err(&data->i2c_client->dev, "Regulator get failed vio rc=%d\n", rc);
			goto reg_vdd_set;
		}

		if (regulator_count_voltages(data->vio) > 0) {
			rc = regulator_set_voltage(data->vio, ltr559_VIO_MIN_UV, ltr559_VIO_MAX_UV);
			if (rc) {
				dev_err(&data->i2c_client->dev, "Regulator set failed vio rc=%d\n", rc);
				goto reg_vio_put;
			}
		}
	}
	return 0;

reg_vio_put:
	regulator_put(data->vio);
reg_vdd_set:
	if (regulator_count_voltages(data->vdd) > 0)
		regulator_set_voltage(data->vdd, 0, ltr559_VDD_MAX_UV);
reg_vdd_put:
	regulator_put(data->vdd);
	return rc;
}

static int ltr559_regulator_power_on(struct ltr559_data *data, bool on)
{
	int rc = 0;

	printk("%s on=%d\n", __func__, on);
	
	if (!on) {
		rc = regulator_disable(data->vdd);
		if (rc) {
			dev_err(&data->i2c_client->dev, "Regulator vdd disable failed rc=%d\n", rc);
			return rc;
		}

		rc = regulator_disable(data->vio);
		if (rc) {
			dev_err(&data->i2c_client->dev, "Regulator vio disable failed rc=%d\n", rc);
			rc = regulator_enable(data->vdd);
			dev_err(&data->i2c_client->dev, "Regulator vio re-enabled rc=%d\n", rc);
			/* Successfully re-enable regulator.
			 * Enter poweron delay and returns error.*/
			if (!rc) {
				rc = -EBUSY;
				goto enable_delay;
			}
		}
		return rc;
	} else {
		rc = regulator_enable(data->vdd);
		if (rc) {
			dev_err(&data->i2c_client->dev, "Regulator vdd enable failed rc=%d\n", rc);
			return rc;
		}

		rc = regulator_enable(data->vio);
		if (rc) {
			dev_err(&data->i2c_client->dev, "Regulator vio enable failed rc=%d\n", rc);
			regulator_disable(data->vdd);
			return rc;
		}
	}

enable_delay:
	mdelay(100);
	dev_dbg(&data->i2c_client->dev, "Sensor regulator power on =%d\n", on);
	return rc;
}

static int ltr559_platform_hw_power_on(bool on)
{
	struct ltr559_data *data;
	int err = 0;

	if (pdev_data == NULL)
		return -ENODEV;

	data = pdev_data;
	if (data->power_on != on) {
		err = ltr559_regulator_power_on(data, on);
		if (err)
			dev_err(&data->i2c_client->dev, "Can't configure regulator!\n");
		else
			data->power_on = on;
	}

	return err;
}

static int ltr559_platform_hw_init(void)
{
	struct i2c_client *client;
	struct ltr559_data *data;
	int error;

	if (pdev_data == NULL)
		return -ENODEV;

	data = pdev_data;
	client = data->i2c_client;

	error = ltr559_regulator_configure(data, true);
	if (error < 0) {
		dev_err(&client->dev, "unable to configure regulator\n");
		return error;
	}

	return 0;
}

static void ltr559_platform_hw_exit(void)
{
	struct ltr559_data *data = pdev_data;

	if (data == NULL)
		return;

	ltr559_regulator_configure(data, false);
}

static int8_t I2C_Read(uint8_t *rxData, uint8_t length)
{
	int8_t index;
	struct i2c_msg data[] = {
		{
			.addr = sensor_info->i2c_client->addr,
			.flags = 0,
			.len = 1,
			.buf = rxData,
		},
		{
			.addr = sensor_info->i2c_client->addr,
			.flags = I2C_M_RD,
			.len = length,
			.buf = rxData,
		},
	};

	for (index = 0; index < I2C_RETRY; index++) {
		if (i2c_transfer(sensor_info->i2c_client->adapter, data, 2) > 0)
			break;
		usleep(10000);
	}

	if (index >= I2C_RETRY) {
		pr_alert("%s I2C Read Fail !!!!\n", __func__);
		return -EIO;
	}

	return 0;
}

static int8_t I2C_Write(uint8_t *txData, uint8_t length)
{
	int8_t index;
	struct i2c_msg data[] = {
		{
			.addr = sensor_info->i2c_client->addr,
			.flags = 0,
			.len = length,
			.buf = txData,
		},
	};

	for (index = 0; index < I2C_RETRY; index++) {
		if (i2c_transfer(sensor_info->i2c_client->adapter, data, 1) > 0)
			break;
		usleep(10000);
	}

	if (index >= I2C_RETRY) {
		pr_alert("%s I2C Write Fail !!!!\n", __func__);
		return -EIO;
	}

	return 0;
}

static int8_t _ltr559_set_bit(struct i2c_client *client, uint8_t set, uint8_t cmd, uint8_t data)
{
	uint8_t buffer[2];
	uint8_t value;
	int8_t ret = 0;

	buffer[0] = cmd;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	if (set)
		value |= data;
	else
		value &= ~data;

	buffer[0] = cmd;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return -EIO;
	}

	return ret;
}

static uint16_t lux_formula(uint16_t ch0_adc, uint16_t ch1_adc, uint8_t eqtn)
{
	uint32_t luxval = 0;
	uint32_t luxval_i = 0;
	uint32_t luxval_f = 0;
	uint16_t ch0_coeff_i = 0;
	uint16_t ch1_coeff_i = 0;
	uint16_t ch0_coeff_f = 0;
	uint16_t ch1_coeff_f = 0;
	int8_t ret;
	uint8_t gain = 1, als_int_fac;
	uint8_t buffer[2];
	uint16_t win_fac = 0;
	int8_t fac = 1;

	buffer[0] = ltr559_ALS_PS_STATUS;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		pr_alert("%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	gain = (buffer[0] & 0x70);
	gain >>= 4;

	if (gain == 0)		/*gain 1*/
		gain = 1;
	else if (gain == 1)	/*gain 2*/
		gain = 2;
	else if (gain == 2)	/*gain 4*/
		gain = 4;
	else if (gain == 3)	/*gain 8*/
		gain = 8;
	else if (gain == 6)	/*gain 48*/
		gain = 48;
	else if (gain == 7)	/*gain 96*/
		gain = 96;

	buffer[0] = ltr559_ALS_MEAS_RATE;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		pr_alert("%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}
	als_int_fac = buffer[0] & 0x38;
	als_int_fac >>= 3;

	if (als_int_fac == 0)
		als_int_fac = 10;
	else if (als_int_fac == 1)
		als_int_fac = 5;
	else if (als_int_fac == 2)
		als_int_fac = 20;
	else if (als_int_fac == 3)
		als_int_fac = 40;
	else if (als_int_fac == 4)
		als_int_fac = 15;
	else if (als_int_fac == 5)
		als_int_fac = 25;
	else if (als_int_fac == 6)
		als_int_fac = 30;
	else if (als_int_fac == 7)
		als_int_fac = 35;

	if (eqtn == 1) {
		ch0_coeff_i = 1;
		ch1_coeff_i = 1;
		ch0_coeff_f = 7743;
		ch1_coeff_f = 1059;
		fac = 1;
		win_fac = 70;
		luxval_i = ((ch0_adc * ch0_coeff_i) + (ch1_adc * ch1_coeff_i)) * win_fac;
		luxval_f = (((ch0_adc * ch0_coeff_f) + (ch1_adc * ch1_coeff_f)) / 100) * win_fac;
	} else if (eqtn == 2) {
		ch0_coeff_i = 4;
		ch1_coeff_i = 1;
		ch0_coeff_f = 2785;
		ch1_coeff_f = 696;
		win_fac = 70;
		if ((ch1_coeff_f * ch1_adc) < (ch0_adc * ch0_coeff_f)) {
			fac = 1;
			luxval_f = (((ch0_adc * ch0_coeff_f) - (ch1_adc * ch1_coeff_f)) / 100) * win_fac;
		} else {
			fac = -1;
			luxval_f = (((ch1_adc * ch1_coeff_f) - (ch0_adc * ch0_coeff_f)) / 100) * win_fac;
		}
		luxval_i = ((ch0_adc * ch0_coeff_i) - (ch1_adc * ch1_coeff_i)) * win_fac;
	} else if (eqtn == 3) {
		ch0_coeff_i = 0;
		ch1_coeff_i = 0;
		ch0_coeff_f = 5926;
		ch1_coeff_f = 1185;
		fac = 1;
		win_fac = 130;
		luxval_i = ((ch0_adc * ch0_coeff_i) + (ch1_adc * ch1_coeff_i)) * win_fac;
		luxval_f = (((ch0_adc * ch0_coeff_f) + (ch1_adc * ch1_coeff_f)) / 100) * win_fac;
	} else if (eqtn == 4) {
		ch0_coeff_i = 0;
		ch1_coeff_i = 0;
		ch0_coeff_f = 0;
		ch1_coeff_f = 0;
		fac = 1;
		luxval_i = 0;
		luxval_f = 0;
	}
	//printk("%s gain=%d,als_int_fac=%d,fac=%d, ch0_adc=%d,ch1_adc=%d ", __func__, gain, als_int_fac, fac, ch0_adc, ch1_adc);
	//printk("eqtn=%d,luxval_i=%d,luxval_f=%d\n", eqtn, luxval_i, luxval_f);
	
	if (fac < 0)
		luxval = (luxval_i  -  (luxval_f / 100)) / (gain * als_int_fac);
	else if (fac == 1)
		luxval = (luxval_i  + ((fac) * luxval_f) / 100) / (gain * als_int_fac);

	return luxval;
}

static uint16_t ratioHysterisis(uint16_t ch0_adc, uint16_t ch1_adc)
{
	int ratio;
	uint8_t buffer[2], eqn_now;
	int8_t ret;
	uint16_t ch0_calc;
	uint32_t luxval = 0;
	int abs_ratio_now_old;

	buffer[0] = ltr559_ALS_CONTR;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		pr_alert("%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	ch0_calc = ch0_adc;
	if ((buffer[0] & 0x20) == 0x20)
		ch0_calc = ch0_adc - ch1_adc;

	if ((ch1_adc + ch0_calc) == 0)
		ratio = 100;
	else
		ratio = (ch1_adc*100) / (ch1_adc + ch0_calc);

	if (ratio < 45)
		eqn_now = 1;
	else if ((ratio >= 45) && (ratio < 64))
		eqn_now = 2;
	else if ((ratio >= 64) && (ratio < 99))
		eqn_now = 3;
	else if (ratio >= 99)
		eqn_now = 4;

	//printk("%s ratio=%d,eqn_now=%d,eqn_prev=%d,ratio_old=%d\n", __func__, ratio, eqn_now, eqn_prev,ratio_old);

	if (eqn_prev == 0) {
		luxval = lux_formula(ch0_calc, ch1_adc, eqn_now);
		ratio_old = ratio;
		eqn_prev = eqn_now;
	} else {
		if (eqn_now == eqn_prev) {
			luxval = lux_formula(ch0_calc, ch1_adc, eqn_now);
			ratio_old = ratio;
			eqn_prev = eqn_now;
		} else {
			abs_ratio_now_old = ratio - ratio_old;
			if (abs_ratio_now_old < 0)
				abs_ratio_now_old *= (-1);
			if (abs_ratio_now_old > RATIO_HYSVAL) {
				luxval = lux_formula(ch0_calc, ch1_adc, eqn_now);
				ratio_old = ratio;
				eqn_prev = eqn_now;
			} else {
				luxval = lux_formula(ch0_calc, ch1_adc, eqn_prev);
			}
		}
	}

	return luxval;
}

static uint16_t read_als_adc_value(struct ltr559_data *ltr559)
{
	int8_t ret = -99;
	uint16_t value = -99;
	int ch0_val, ch1_val;
	uint8_t buffer[4], als_ps_status;

	buffer[0] = ltr559_ALS_PS_STATUS;
	ret = I2C_Read(buffer, 1);
	als_ps_status = buffer[0];
	if(0 == (buffer[0] & 0X04))
	{
//		APS_DBG("%s,0x8C=%X, ALS data is not ready,return lux_val_prev=%d\n",__func__, buffer[0], lux_val_prev);
		return lux_val_prev;
	}
	
	buffer[0] = ltr559_ALS_DATA_CH1_0;
	ret = I2C_Read(buffer, 4);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return lux_val_prev;
	}

	ch0_val = (uint16_t)buffer[2] | ((uint16_t)buffer[3] << 8);
	dev_dbg(&ltr559->i2c_client->dev, "%s | als_ch0 value = 0x%04X\n", __func__, ch0_val);

	if (ch0_val > ALS_MAX_MEASURE_VAL) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Value Error: 0x%X\n", __func__, ch0_val);
	}
	ch0_val &= ALS_VALID_MEASURE_MASK;

	ch1_val = (uint16_t)buffer[0] | ((uint16_t)buffer[1] << 8);
	dev_dbg(&ltr559->i2c_client->dev, "%s | als_ch1 value = 0x%04X\n", __func__, ch1_val);

	if (ch1_val > ALS_MAX_MEASURE_VAL) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Value Error: 0x%X\n", __func__, ch1_val);
	}
	ch1_val &= ALS_VALID_MEASURE_MASK;

	buffer[0] = ltr559_ALS_CONTR;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return lux_val_prev;
	}

	if ((ch0_val == 0) && (ch1_val > 50))
		value = lux_val_prev;
	else {
		value = ratioHysterisis(ch0_val, ch1_val);
	}

	if ((value > ALS_MAX_MEASURE_VAL) || (((ch0_val + ch1_val) > ALS_MAX_MEASURE_VAL) && (als_ps_status & 0x80)))
		value = ALS_MAX_MEASURE_VAL;
	lux_val_prev = value;

 	//printk("%s,ch0=%d,ch1=%d,value=%d\n",__func__, ch0_val,ch1_val, value);
	return value;
}

static uint16_t read_ps_adc_value(struct ltr559_data *ltr559)
{
	int8_t ret = -99;
	uint16_t value = -99;
	uint16_t ps_val;
	uint8_t buffer[4];

	buffer[0] = ltr559_PS_DATA_0;
	ret = I2C_Read(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	ps_val = (uint16_t)buffer[0] | ((uint16_t)buffer[1] << 8);
	dev_dbg(&ltr559->i2c_client->dev, "%s | ps value = 0x%04X\n", __func__, ps_val);
	if (ps_val > PS_MAX_MEASURE_VAL) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS Value Error: 0x%X\n", __func__, ps_val);
	}
	ps_val &= PS_VALID_MEASURE_MASK;

	value = ps_val;

	return value;
}

static int8_t als_mode_setup(uint8_t alsMode_set_reset, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[1];

	ret = _ltr559_set_bit(ltr559->i2c_client, alsMode_set_reset, ltr559_ALS_CONTR, ALS_MODE_ACTIVE);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s ALS mode setup fail...\n", __func__);
		return ret;
	}
	
	buffer[0] = ltr559_ALS_CONTR;
	I2C_Read(buffer, 1);
	
	return ret;
}

static int8_t als_sw_reset_setup(uint8_t alsSWReset_set_reset, struct ltr559_data *ltr559)
{
	int8_t ret = 0;

	ret = _ltr559_set_bit(ltr559->i2c_client, alsSWReset_set_reset, ltr559_ALS_CONTR, ALS_SW_RESET);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s ALS sw reset setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t als_gain_setup(uint8_t alsgain_range, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_ALS_CONTR;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xE3;

	if (alsgain_range == 1)
		value |= ALS_GAIN_1x;
	else if (alsgain_range == 2)
		value |= ALS_GAIN_2x;
	else if (alsgain_range == 4)
		value |= ALS_GAIN_4x;
	else if (alsgain_range == 8)
		value |= ALS_GAIN_8x;
	else if (alsgain_range == 48)
		value |= ALS_GAIN_48x;
	else if (alsgain_range == 96)
		value |= ALS_GAIN_96x;

	buffer[0] = ltr559_ALS_CONTR;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s ALS gain setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t als_contr_setup(uint8_t als_contr_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_ALS_CONTR;

	/* Default settings used for now. */
	buffer[1] = als_contr_val;
	buffer[1] &= 0x1F;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev,"%s | ALS_CONTR (0x%02X) setup fail...", __func__, buffer[0]);
	}

	return ret;
}

static int8_t als_contr_readback(uint8_t rdbck_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_ALS_CONTR;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (rdbck_type == ALS_MODE_RDBCK)
		*retVal = value & 0x01;
	else if (rdbck_type == ALS_SWRT_RDBCK)
		*retVal = (value & 0x02) >> 1;
	else if (rdbck_type == ALS_GAIN_RDBCK)
		*retVal = (value & 0x1C) >> 2;
	else if (rdbck_type == ALS_CONTR_RDBCK)
		*retVal = value & 0x1F;

	return ret;
}

static int8_t ps_mode_setup(uint8_t psMode_set_reset, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[1];
    
	ret = _ltr559_set_bit(ltr559->i2c_client, psMode_set_reset, ltr559_PS_CONTR, PS_MODE_ACTIVE);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS mode setup fail...\n", __func__);
		return ret;
	}
	
	buffer[0] = ltr559_PS_CONTR;
	I2C_Read(buffer, 1);
	
	return ret;
}

static int8_t ps_gain_setup(uint8_t psgain_range, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_CONTR;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xF3;

	if (psgain_range == 16)
		value |= PS_GAIN_16x;
	else if (psgain_range == 32)
		value |= PS_GAIN_32x;
	else if (psgain_range == 64)
		value |= PS_GAIN_64x;

	buffer[0] = ltr559_PS_CONTR;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS gain setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t ps_satu_indica_setup(uint8_t pssatuindica_enable, struct ltr559_data *ltr559)
{
	int8_t ret = 0;

	ret = _ltr559_set_bit(ltr559->i2c_client, pssatuindica_enable, ltr559_PS_CONTR, PS_SATUR_INDIC_EN);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS saturation indicator setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t ps_contr_setup(uint8_t ps_contr_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_PS_CONTR;

	/* Default settings used for now. */
	buffer[1] = ps_contr_val;
	buffer[1] &= 0x2F;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | PS_CONTR (0x%02X) setup fail...", __func__, buffer[0]);
	}

	return ret;
}

static int8_t ps_contr_readback(uint8_t rdbck_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_CONTR;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (rdbck_type == PS_MODE_RDBCK)
		*retVal = (value & 0x03);
	else if (rdbck_type == PS_GAIN_RDBCK)
		*retVal = (value & 0x0C) >> 2;
	else if (rdbck_type == PS_SATUR_RDBCK)
		*retVal = (value & 0x20) >> 5;
	else if (rdbck_type == PS_CONTR_RDBCK)
		*retVal = value & 0x2F;

	return ret;
}

static int8_t ps_ledCurrent_setup(uint8_t psledcurr_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_LED;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xF8;

	if (psledcurr_val == 5)
		value |= LED_CURR_5MA;
	else if (psledcurr_val == 10)
		value |= LED_CURR_10MA;
	else if (psledcurr_val == 20)
		value |= LED_CURR_20MA;
	else if (psledcurr_val == 50)
		value |= LED_CURR_50MA;
	else if (psledcurr_val == 100)
		value |= LED_CURR_100MA;

	buffer[0] = ltr559_PS_LED;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS LED current setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t ps_ledCurrDuty_setup(uint8_t psleddutycycle_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_LED;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xE7;

	if (psleddutycycle_val == 25)
		value |= LED_CURR_DUTY_25PC;
	else if (psleddutycycle_val == 50)
		value |= LED_CURR_DUTY_50PC;
	else if (psleddutycycle_val == 75)
		value |= LED_CURR_DUTY_75PC;
	else if (psleddutycycle_val == 100)
		value |= LED_CURR_DUTY_100PC;

	buffer[0] = ltr559_PS_LED;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS LED current duty setup fail...\n", __func__);
		return ret;
	}

	return ret;
}


static int8_t ps_ledPulseFreq_setup(uint8_t pspulreq_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_LED;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0x1F;

	if (pspulreq_val == 30)
		value |= LED_PUL_FREQ_30KHZ;
	else if (pspulreq_val == 40)
		value |= LED_PUL_FREQ_40KHZ;
	else if (pspulreq_val == 50)
		value |= LED_PUL_FREQ_50KHZ;
	else if (pspulreq_val == 60)
		value |= LED_PUL_FREQ_60KHZ;
	else if (pspulreq_val == 70)
		value |= LED_PUL_FREQ_70KHZ;
	else if (pspulreq_val == 80)
		value |= LED_PUL_FREQ_80KHZ;
	else if (pspulreq_val == 90)
		value |= LED_PUL_FREQ_90KHZ;
	else if (pspulreq_val == 100)
		value |= LED_PUL_FREQ_100KHZ;

	buffer[0] = ltr559_PS_LED;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS LED pulse frequency setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t ps_led_setup(uint8_t ps_led_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_PS_LED;

	/* Default settings used for now. */
	buffer[1] = ps_led_val;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | PS_LED (0x%02X) setup fail...", __func__, buffer[0]);
	}

	return ret;
}

static int8_t ps_led_readback(uint8_t rdbck_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_LED;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (rdbck_type == LED_CURR_RDBCK)
		*retVal = (value & 0x07);
	else if (rdbck_type == LED_CURR_DUTY_RDBCK)
		*retVal = (value & 0x18) >> 3;
	else if (rdbck_type == LED_PUL_FREQ_RDBCK)
		*retVal = (value & 0xE0) >> 5;
	else if (rdbck_type == PS_LED_RDBCK)
		*retVal = value;

	return ret;
}

static int8_t ps_ledPulseCount_setup(uint8_t pspulsecount_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_PS_N_PULSES;

	/* Default settings used for now. */
	if (pspulsecount_val > 15)
		pspulsecount_val = 15;

	buffer[1] = pspulsecount_val;
	buffer[1] &= 0x0F;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | PS_LED_COUNT (0x%02X) setup fail...", __func__, buffer[0]);
	}

	return ret;
}

static int8_t ps_ledPulseCount_readback(uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3], value;

	buffer[0] = ltr559_PS_N_PULSES;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	*retVal = value;

	return ret;
}

static int8_t ps_meas_rate_setup(uint16_t meas_rate_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_PS_MEAS_RATE;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xF0;

	if (meas_rate_val == 50)
		value |= PS_MEAS_RPT_RATE_50MS;
	else if (meas_rate_val == 70)
		value |= PS_MEAS_RPT_RATE_70MS;
	else if (meas_rate_val == 100)
		value |= PS_MEAS_RPT_RATE_100MS;
	else if (meas_rate_val == 200)
		value |= PS_MEAS_RPT_RATE_200MS;
	else if (meas_rate_val == 500)
		value |= PS_MEAS_RPT_RATE_500MS;
	else if (meas_rate_val == 1000)
		value |= PS_MEAS_RPT_RATE_1000MS;
	else if (meas_rate_val == 2000)
		value |= PS_MEAS_RPT_RATE_2000MS;
	else if (meas_rate_val == 10)
		value |= PS_MEAS_RPT_RATE_10MS;

	buffer[0] = ltr559_PS_MEAS_RATE;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS measurement rate setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t ps_meas_rate_readback(uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3], value;

	buffer[0] = ltr559_PS_MEAS_RATE;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	*retVal = (value & 0x0F);

	return ret;
}

static int8_t als_meas_rate_setup(uint16_t meas_rate_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_ALS_MEAS_RATE;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xF8;

	if (meas_rate_val == 50)
		value |= ALS_MEAS_RPT_RATE_50MS;
	else if (meas_rate_val == 100)
		value |= ALS_MEAS_RPT_RATE_100MS;
	else if (meas_rate_val == 200)
		value |= ALS_MEAS_RPT_RATE_200MS;
	else if (meas_rate_val == 500)
		value |= ALS_MEAS_RPT_RATE_500MS;
	else if (meas_rate_val == 1000)
		value |= ALS_MEAS_RPT_RATE_1000MS;
	else if (meas_rate_val == 2000)
		value |= ALS_MEAS_RPT_RATE_2000MS;

	buffer[0] = ltr559_ALS_MEAS_RATE;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s ALS measurement rate setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t als_integ_time_setup(uint16_t integ_time_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_ALS_MEAS_RATE;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xC7;

	if (integ_time_val == 100)
		value |= ALS_INTEG_TM_100MS;
	else if (integ_time_val == 50)
		value |= ALS_INTEG_TM_50MS;
	else if (integ_time_val == 200)
		value |= ALS_INTEG_TM_200MS;
	else if (integ_time_val == 400)
		value |= ALS_INTEG_TM_400MS;
	else if (integ_time_val == 150)
		value |= ALS_INTEG_TM_150MS;
	else if (integ_time_val == 250)
		value |= ALS_INTEG_TM_250MS;
	else if (integ_time_val == 300)
		value |= ALS_INTEG_TM_300MS;
	else if (integ_time_val == 350)
		value |= ALS_INTEG_TM_350MS;

	buffer[0] = ltr559_ALS_MEAS_RATE;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s ALS integration time setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t als_meas_rate_reg_setup(uint8_t als_meas_rate_reg_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_ALS_MEAS_RATE;

	buffer[1] = als_meas_rate_reg_val;
	buffer[1] &= 0x3F;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | ALS_MEAS_RATE (0x%02X) setup fail...", __func__, buffer[0]);
	}

	return ret;
}

static int8_t als_meas_rate_readback(uint8_t rdbck_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_ALS_MEAS_RATE;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (rdbck_type == ALS_MEAS_RPT_RATE_RDBCK)
		*retVal = (value & 0x07);
	else if (rdbck_type == ALS_INTEG_TM_RDBCK)
		*retVal = (value & 0x38) >> 3;
	else if (rdbck_type == ALS_MEAS_RATE_RDBCK)
		*retVal = (value & 0x3F);

	return ret;
}

static int8_t part_ID_reg_readback(uint8_t rdbck_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[1], value;

	buffer[0] = ltr559_PART_ID;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (rdbck_type == PART_NUM_ID_RDBCK)
		*retVal = (value & 0xF0) >> 4;
	else if (rdbck_type == REVISION_ID_RDBCK)
		*retVal = value & 0x0F;
	else if (rdbck_type == PART_ID_REG_RDBCK)
		*retVal = value;

	return ret;
}

static int8_t manu_ID_reg_readback(uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[1], value;

	buffer[0] = ltr559_MANUFACTURER_ID;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	*retVal = value;

	return ret;
}

static int8_t als_ps_status_reg(uint8_t data_status_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_ALS_PS_STATUS;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (data_status_type == PS_DATA_STATUS_RDBCK)
		*retVal = (value & 0x01);
	else if (data_status_type == PS_INTERR_STATUS_RDBCK)
		*retVal = (value & 0x02) >> 1;
	else if (data_status_type == ALS_DATA_STATUS_RDBCK)
		*retVal = (value & 0x04) >> 2;
	else if (data_status_type == ALS_INTERR_STATUS_RDBCK)
		*retVal = (value & 0x08) >> 3;
	else if (data_status_type == ALS_GAIN_STATUS_RDBCK)
		*retVal = (value & 0x70) >> 4;
	else if (data_status_type == ALS_VALID_STATUS_RDBCK)
		*retVal = (value & 0x80) >> 7;
	else if (data_status_type == ALS_PS_STATUS_RDBCK)
		*retVal = value;

	return ret;
}


static int8_t als_ch0ch1raw_calc_readback(uint16_t *retVal1, uint16_t *retVal2,
			uint16_t *retVal3, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[11];
	uint16_t value1, value2, value3;

	buffer[0] = ltr559_ALS_DATA_CH1_0;
	ret = I2C_Read(buffer, 4);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value1 = ((int)buffer[2]) + ((int)buffer[3] << 8); /* CH0*/
	value2 = ((int)buffer[0]) + ((int)buffer[1] << 8); /* CH1*/

	value3 = ratioHysterisis(value1, value2);

	*retVal1 = value1;
	*retVal2 = value2;
	*retVal3 = value3;

	return ret;
}

static int8_t interrupt_mode_setup(uint8_t interr_mode_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_INTERRUPT;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xFC;

	if (interr_mode_val == 0)
		value |= INT_MODE_00;
	else if (interr_mode_val == 1)
		value |= INT_MODE_PS_TRIG;
	else if (interr_mode_val == 2)
		value |= INT_MODE_ALS_TRIG;
	else if (interr_mode_val == 3)
		value |= INT_MODE_ALSPS_TRIG;

	buffer[0] = ltr559_INTERRUPT;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Interrupt mode setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t interrupt_polarity_setup(uint8_t interr_polar_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_INTERRUPT;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value &= 0xFB;

	if (interr_polar_val == 0)
		value |= INT_POLAR_ACT_LO;
	else if (interr_polar_val == 1)
		value |= INT_POLAR_ACT_HI;

	buffer[0] = ltr559_INTERRUPT;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Interrupt polarity setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t interrupt_setup(uint8_t interrupt_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_INTERRUPT;

	/* Default settings used for now. */
	buffer[1] = interrupt_val;
	buffer[1] &= 0x07;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s |Interrupt (0x%02X) setup fail...", __func__, buffer[0]);
	}

	return ret;
}

static int8_t interrupt_readback(uint8_t rdbck_type, uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_INTERRUPT;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];

	if (rdbck_type == INT_MODE_RDBCK)
		*retVal = (value & 0x03);
	else if (rdbck_type == INT_POLAR_RDBCK)
		*retVal = (value & 0x04) >> 2;
	else if (rdbck_type == INT_INTERRUPT_RDBCK)
		*retVal = (value & 0x07);

	return ret;
}

static int8_t ps_offset_setup(uint16_t ps_offset_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[3];

	buffer[0] = ltr559_PS_OFFSET_1;
	buffer[1] = (ps_offset_val >> 8) & 0x03;
	buffer[2] = (ps_offset_val & 0xFF);

	ret = I2C_Write(buffer, 3);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s PS offset setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t ps_offset_readback(uint16_t *offsetval, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2];
	uint16_t value;

	buffer[0] = ltr559_PS_OFFSET_1;
	ret = I2C_Read(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	value <<= 8;
	value += buffer[1];

	*offsetval = value;

	return ret;
}

static int8_t interrupt_persist_setup(uint8_t interr_persist_val, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	value = interr_persist_val;

	buffer[0] = ltr559_INTERRUPT_PRST;
	buffer[1] = value;
	ret = I2C_Write(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Interrupt persist setup fail...\n", __func__);
		return ret;
	}

	return ret;
}

static int8_t interrupt_prst_readback(uint8_t *retVal, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[2], value;

	buffer[0] = ltr559_INTERRUPT_PRST;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value = buffer[0];
	*retVal = value;

	return ret;
}

static int8_t set_als_range(uint16_t lt, uint16_t ht, uint8_t lo_hi)
{
	int8_t ret;
	uint8_t buffer[5], num_data = 0;

	if (lo_hi == LO_LIMIT) {
		buffer[0] = ltr559_ALS_THRES_LOW_0;
		buffer[1] = lt & 0xFF;
		buffer[2] = (lt >> 8) & 0xFF;
		num_data = 3;
	} else if (lo_hi == HI_LIMIT) {
		buffer[0] = ltr559_ALS_THRES_UP_0;
		buffer[1] = ht & 0xFF;
		buffer[2] = (ht >> 8) & 0xFF;
		num_data = 3;
	} else if (lo_hi == LO_N_HI_LIMIT) {
		buffer[0] = ltr559_ALS_THRES_UP_0;
		buffer[1] = ht & 0xFF;
		buffer[2] = (ht >> 8) & 0xFF;
		buffer[3] = lt & 0xFF;
		buffer[4] = (lt >> 8) & 0xFF;
		num_data = 5;
	}

	ret = I2C_Write(buffer, num_data);
	if (ret < 0) {
		pr_alert("%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}
	dev_dbg(&sensor_info->i2c_client->dev, "%s Set als range:0x%04x - 0x%04x\n", __func__, lt, ht);

	return ret;
}

static int8_t als_range_readback(uint16_t *lt, uint16_t *ht, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[5];
	uint16_t value_lo, value_hi;

	buffer[0] = ltr559_ALS_THRES_UP_0;
	ret = I2C_Read(buffer, 4);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value_lo = buffer[3];
	value_lo <<= 8;
	value_lo += buffer[2];
	*lt = value_lo;

	value_hi = buffer[1];
	value_hi <<= 8;
	value_hi += buffer[0];
	*ht = value_hi;

	return ret;
}

static int8_t set_ps_range(uint16_t lt, uint16_t ht, uint8_t lo_hi, struct ltr559_data *ltr559)
{
	int8_t ret;
	uint8_t buffer[5], num_data = 0;

	printk("ltr559 %s lo_hi=%d lt=%d ht=%d\n", __func__, lo_hi, lt, ht);
	if(ht > PS_MAX_MEASURE_VAL)
	{
		printk("Too big high_threshold(%d) to be set! Please pay attention to that!\n", ht);
		ht = PS_MAX_MEASURE_VAL;
	}
	if(lt > PS_MAX_MEASURE_VAL)
	{
		printk("Too big low_threshold(%d) to be set! Please pay attention to that!\n", lt);
		lt = PS_MAX_MEASURE_VAL;
	}
	
	if (lo_hi == LO_LIMIT) {
		buffer[0] = ltr559_PS_THRES_LOW_0;
		buffer[1] = lt & 0xFF;
		buffer[2] = (lt >> 8) & 0x07;
		num_data = 3;
	} else if (lo_hi == HI_LIMIT) {
		buffer[0] = ltr559_PS_THRES_UP_0;
		buffer[1] = ht & 0xFF;
		buffer[2] = (ht >> 8) & 0x07;
		num_data = 3;
	} else if (lo_hi == LO_N_HI_LIMIT) {
		buffer[0] = ltr559_PS_THRES_UP_0;
		buffer[1] = ht & 0xFF;
		buffer[2] = (ht >> 8) & 0x07;
		buffer[3] = lt & 0xFF;
		buffer[4] = (lt >> 8) & 0x07;
		num_data = 5;
	}

	ret = I2C_Write(buffer, num_data);
	if (ret < 0) {
		pr_alert("%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}
	dev_dbg(&ltr559->i2c_client->dev, "%s Set ps range:0x%04x - 0x%04x\n", __func__, lt, ht);

	return ret;
}

static int8_t ps_range_readback(uint16_t *lt, uint16_t *ht, struct ltr559_data *ltr559)
{
	int8_t ret = 0;
	uint8_t buffer[5];
	uint16_t value_lo, value_hi;

	buffer[0] = ltr559_PS_THRES_UP_0;
	ret = I2C_Read(buffer, 4);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}

	value_lo = buffer[3];
	value_lo <<= 8;
	value_lo += buffer[2];
	*lt = value_lo;

	value_hi = buffer[1];
	value_hi <<= 8;
	value_hi += buffer[0];
	*ht = value_hi;

	return ret;
}

static void report_ps_input_event(struct ltr559_data *ltr559)
{
	uint16_t adc_value;
	ktime_t timestamp;

	adc_value = read_ps_adc_value(ltr559);

	if ((adc_value > ltr559->ps_highthresh) || (adc_value < ltr559->ps_lowthresh)) {
		if (adc_value > ltr559->ps_highthresh) {
			timestamp = ktime_get_boottime();
			input_report_abs(ltr559->ps_input_dev, ABS_DISTANCE, NEAR_VAL);
			input_event(ltr559->ps_input_dev, EV_SYN, SYN_TIME_SEC, ktime_to_timespec(timestamp).tv_sec);
			input_event(ltr559->ps_input_dev, EV_SYN, SYN_TIME_NSEC, ktime_to_timespec(timestamp).tv_nsec);
			input_sync(ltr559->ps_input_dev);
			printk("ltr559 report near! adc_value=%d ntf_final=%d ftn_final=%d\n", adc_value, ltr559->ps_lowthresh, ltr559->ps_highthresh);
			set_ps_range(ltr559->ps_lowthresh, PS_MAX_MEASURE_VAL, LO_N_HI_LIMIT,ltr559);
		}

		if (adc_value < ltr559->ps_lowthresh) {
			timestamp = ktime_get_boottime();
			input_report_abs(ltr559->ps_input_dev, ABS_DISTANCE, FAR_VAL);
			input_event(ltr559->ps_input_dev, EV_SYN, SYN_TIME_SEC, ktime_to_timespec(timestamp).tv_sec);
			input_event(ltr559->ps_input_dev, EV_SYN, SYN_TIME_NSEC, ktime_to_timespec(timestamp).tv_nsec);
			input_sync(ltr559->ps_input_dev);
			printk("ltr559 report far!adc_value=%d ntf_final=%d ftn_final=%d\n", adc_value, ltr559->ps_lowthresh, ltr559->ps_highthresh);
			set_ps_range(PS_MIN_MEASURE_VAL, ltr559->ps_highthresh, LO_N_HI_LIMIT,ltr559);
		}
	}
}

static void report_als_input_event(struct ltr559_data *ltr559)
{
	uint16_t adc_value;
	ktime_t timestamp;

	timestamp = ktime_get_boottime();
	adc_value = read_als_adc_value(ltr559);

	input_report_abs(ltr559->als_input_dev, ABS_MISC, adc_value);
	input_event(ltr559->als_input_dev, EV_SYN, SYN_TIME_SEC, ktime_to_timespec(timestamp).tv_sec);
	input_event(ltr559->als_input_dev, EV_SYN, SYN_TIME_NSEC, ktime_to_timespec(timestamp).tv_nsec);	
	input_sync(ltr559->als_input_dev);
}

static void ltr559_als_polling_work_handler(struct work_struct *work)
{
	struct ltr559_data *data = container_of(work, struct ltr559_data, als_dwork.work);
	report_als_input_event(data);
	queue_delayed_work(data->workqueue, &data->als_dwork, msecs_to_jiffies(data->als_poll_delay));
}

static void ltr559_schedwork(struct work_struct *work)
{
	int8_t ret;
	uint8_t status;
	uint8_t	interrupt_stat, newdata;
	struct ltr559_data *ltr559 = sensor_info;
	uint8_t buffer[2];
	
	buffer[0] = ltr559_ALS_PS_STATUS;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return;
	}
	
	status = buffer[0];
	interrupt_stat = status & 0x0A;
	newdata = status & 0x05;

	/* PS interrupt and PS with new data*/
	if ((interrupt_stat & 0x02) && (newdata & 0x01)) {
		ltr559->ps_irq_flag = 1;
		report_ps_input_event(ltr559);
		ltr559->ps_irq_flag = 0;
	}
	/* ALS interrupt and ALS with new data*/
	if ((interrupt_stat & 0x08) && (newdata & 0x04)) {
		ltr559->als_irq_flag = 1;
		report_als_input_event(ltr559);
		ltr559->als_irq_flag = 0;
	}
	enable_irq(ltr559->irq);
}

static DECLARE_WORK(irq_workqueue, ltr559_schedwork);

static irqreturn_t ltr559_irq_handler(int irq, void *data)
{
	struct ltr559_data *ltr559 = data;
	disable_irq_nosync(ltr559->irq);
	schedule_work(&irq_workqueue);
	return IRQ_HANDLED;
}

static int ltr559_setup_irq(struct ltr559_data *ltr559)
{
	int rc = 0;
	rc = gpio_request(ltr559->gpio_int_no, DEVICE_NAME);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: GPIO %d Request Fail (%d)\n", __func__, ltr559->gpio_int_no, rc);
		return rc;
	}

	rc = gpio_direction_input(ltr559->gpio_int_no);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Set GPIO %d as Input Fail (%d)\n", __func__, ltr559->gpio_int_no, rc);
		goto out1;
	}

	/* Configure an active low trigger interrupt for the device */
	rc = request_irq(ltr559->irq, ltr559_irq_handler, IRQF_TRIGGER_LOW, DEVICE_NAME, ltr559);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev,
			"%s: Request IRQ (%d) for GPIO %d Fail (%d)\n", __func__, ltr559->irq, ltr559->gpio_int_no, rc);
		goto out1;
	}
	disable_irq(ltr559->irq);

	return rc;

out1:
	gpio_free(ltr559->gpio_int_no);
	return rc;
}

static int8_t ps_enable_init(struct ltr559_data *ltr559)
{
	int8_t rc = 0;
	uint8_t buffer[1]; /* for dummy read*/
	
	rc = ps_led_setup(0x7F, ltr559);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED Setup Fail...\n", __func__);
		return rc;
	}

	rc = ps_ledPulseCount_setup(0x04, ltr559);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED pulse count setup Fail...\n", __func__);
	}

	rc = ps_meas_rate_setup(10, ltr559);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS MeasRate Setup Fail...\n", __func__);
		return rc;
	}

	rc = ps_contr_setup(0x00, ltr559);
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev,
			"%s: PS Enable Fail...\n", __func__);
		return rc;
	}

	/* dummy read*/
	buffer[0] = ltr559_PS_CONTR;
	I2C_Read(buffer, 1);
	/* dummy read*/

	return rc;
}

static int8_t als_enable_init(struct ltr559_data *ltr559)
{
	int8_t rc = 0;
	uint8_t buffer[1]; /* for dummy read*/
	
	rc = als_meas_rate_reg_setup(0x01, ltr559);//als integration time:100ms  measurement rate:100ms
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_Meas_Rate register Setup Fail...\n", __func__);
		return rc;
	}

	rc = als_contr_setup(0x00, ltr559);//als gain 1X
	if (rc < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Enable Fail...\n", __func__);
		return rc;
	}

	/* dummy read*/
	buffer[0] = ltr559_ALS_CONTR;
	I2C_Read(buffer, 1);
	/* dumy read*/

	return rc;
}

static ssize_t als_adc_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	uint16_t value;
	int ret;
	struct ltr559_data *ltr559 = sensor_info;

	value = read_als_adc_value(ltr559);
	ret = snprintf(buf, PAGE_SIZE, "%d\n", value);

	return ret;
}
static DEVICE_ATTR(als_adc, 0444, als_adc_show, NULL);

static ssize_t ps_adc_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	uint16_t value;
	int ret;
	struct ltr559_data *ltr559 = sensor_info;

	value = read_ps_adc_value(ltr559);
	ret = snprintf(buf, PAGE_SIZE, "%d\n", value);

	return ret;
}
static DEVICE_ATTR(ps_adc, 0444, ps_adc_show, NULL);

static ssize_t psadcsaturationBit_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	uint16_t value;
	uint8_t saturation_bit;
	int ret;
	uint8_t buffer[3];
	struct ltr559_data *ltr559 = sensor_info;

	buffer[0] = ltr559_PS_DATA_0;
	ret = I2C_Read(buffer, 2);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s | 0x%02X", __func__, buffer[0]);
		return ret;
	}
	value = (uint16_t)buffer[0] | ((uint16_t)buffer[1] << 8);
	saturation_bit = (value >> 15);
	value &= PS_VALID_MEASURE_MASK;
	ret = snprintf(buf, PAGE_SIZE, "%d %d\n", value, saturation_bit);

	return ret;
}

static DEVICE_ATTR(psadcsaturationBit, 0444, psadcsaturationBit_show, NULL);

static ssize_t ltr559help_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	pr_info("To show ALS value : cat als_adc\n");
	pr_info("To show PS value : cat ps_adc\n");
	pr_info("To show PS value with saturation bit : cat psadcsaturationBit\n\n");

	/* address 0x80*/
	pr_info("Address 0x80 (ALS_CONTR)\n");
	pr_info("ALS active mode : echo 1 > enable\n");
	pr_info("ALS standby mode : echo 0 > enable\n");
	pr_info("To read ALS mode : cat enable\n\n");

	pr_info("ALS SW reset : echo 1 > alsswresetsetup\n");
	pr_info("ALS SW not reset : echo 0 > alsswresetsetup\n");
	pr_info("To read ALS SW reset bit : cat alsswresetsetup\n\n");

	pr_info("ALS gain 1x : echo 1 > alsgainsetup\n");
	pr_info("ALS gain 2x : echo 2 > alsgainsetup\n");
	pr_info("ALS gain 4x : echo 4 > alsgainsetup\n");
	pr_info("ALS gain 8x : echo 8 > alsgainsetup\n");
	pr_info("ALS gain 48x : echo 48 > alsgainsetup\n");
	pr_info("ALS gain 96x : echo 96 > alsgainsetup\n");
	pr_info("To read ALS gain : cat alsgainsetup\n\n");

	pr_info("Write ALS_CONTR register: echo [hexcode value] > alscontrsetup\n");
	pr_info("Example...to write 0x13 : echo 13 > alscontrsetup\n");
	pr_info("To read register ALS_CONTR (0x80) : cat alscontrsetup\n\n");
	/* address 0x80*/

	/* address 0x81*/
	pr_info("Address 0x81 (PS_CONTR)\n");
	pr_info("PS active mode : echo 1 > enable\n");
	pr_info("PS standby mode : echo 0 > enable\n");
	pr_info("To read PS mode : cat enable\n\n");

	pr_info("PS gain x16 : echo 16 > psgainsetup\n");
	pr_info("PS gain x32 : echo 32 > psgainsetup\n");
	pr_info("PS gain x64 : echo 64 > psgainsetup\n");
	pr_info("To read PS gain : cat psgainsetup\n\n");

	pr_info("PS saturation indicator enable : echo 1 > pssatuindicasetup\n");
	pr_info("PS saturation indicator disable : echo 0 > pssatuindicasetup\n");
	pr_info("To read back PS saturation indicator : cat pssatuindicasetup\n\n");

	pr_info("Example...to write 0x13 : echo 13 > pscontrsetup\n");
	pr_info("To read register PS_CONTR (0x81) : cat pscontrsetup\n\n");
	/* address 0x81*/

	/* address 0x82*/
	pr_info("Address 0x82 (PS_LED)\n");
	pr_info("LED current 5mA : echo 5 > psledcurrsetup\n");
	pr_info("LED current 10mA : echo 10 > psledcurrsetup\n");
	pr_info("LED current 20mA : echo 20 > psledcurrsetup\n");
	pr_info("LED current 50mA : echo 50 > psledcurrsetup\n");
	pr_info("LED current 100mA : echo 100 > psledcurrsetup\n");
	pr_info("To read LED current : cat psledcurrsetup\n\n");

	pr_info("LED current duty 25%% : echo 25 > psledcurrduty\n");
	pr_info("LED current duty 50%% : echo 50 > psledcurrduty\n");
	pr_info("LED current duty 75%% : echo 75 > psledcurrduty\n");
	pr_info("LED current duty 100%% : echo 100 > psledcurrduty\n");
	pr_info("To read LED current duty : cat psledcurrduty\n\n");

	pr_info("LED pulse freq 30kHz : echo 30 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 40kHz : echo 40 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 50kHz : echo 50 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 60kHz : echo 60 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 70kHz : echo 70 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 80kHz : echo 80 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 90kHz : echo 90 > psledpulsefreqsetup\n");
	pr_info("LED pulse freq 100kHz : echo 100 > psledpulsefreqsetup\n");
	pr_info("To read LED pulse freq : cat psledpulsefreqsetup\n\n");

	pr_info("Example...to write 0x13 : echo 13 > psledsetup\n");
	pr_info("To read register PS_LED (0x82) : cat psledsetup\n\n");
	/* address 0x82*/

	/* address 0x83*/
	pr_info("Address 0x83 (PS_N_PULSES)\n");
	pr_info("[pulse count num] must be 0 to 15, inclusive\n");
	pr_info("Example...to set 0 count : echo 0 > psledpulsecountsetup\n");
	pr_info("Example...to set 13 counts : echo 13 > psledpulsecountsetup\n");
	/* address 0x83*/
	/* address 0x84*/
	pr_info("Address 0x84 (PS_MEAS_RATE)\n");
	pr_info("PS meas repeat rate 50ms : echo 50 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 70ms : echo 70 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 100ms : echo 100 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 200ms : echo 200 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 500ms : echo 500 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 1000ms : echo 1000 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 2000ms : echo 2000 > psmeasratesetup\n");
	pr_info("PS meas repeat rate 10ms : echo 10 > psmeasratesetup\n");
	pr_info("To read register PS_MEAS_RATE (0x84) : cat psmeasratesetup\n\n");
	/* address 0x84*/

	/* address 0x85*/
	pr_info("Address 0x85 (ALS_MEAS_RATE)\n");
	pr_info("ALS meas repeat rate 50ms : echo 50 > alsmeasratesetup\n");
	pr_info("ALS meas repeat rate 100ms : echo 100 > alsmeasratesetup\n");
	pr_info("ALS meas repeat rate 200ms : echo 200 > alsmeasratesetup\n");
	pr_info("ALS meas repeat rate 500ms : echo 500 > alsmeasratesetup\n");
	pr_info("ALS meas repeat rate 1000ms : echo 1000 > alsmeasratesetup\n");
	pr_info("ALS meas repeat rate 2000ms : echo 2000 > alsmeasratesetup\n");
	pr_info("To read ALS meas repeat rate : cat alsmeasratesetup\n\n");

	pr_info("ALS integration time 100ms : echo 100 > alsintegtimesetup\n");
	pr_info("ALS integration time 50ms : echo 50 > alsintegtimesetup\n");
	pr_info("ALS integration time 200ms : echo 200 > alsintegtimesetup\n");
	pr_info("ALS integration time 400ms : echo 400 > alsintegtimesetup\n");
	pr_info("ALS integration time 150ms : echo 150 > alsintegtimesetup\n");
	pr_info("ALS integration time 250ms : echo 250 > alsintegtimesetup\n");
	pr_info("ALS integration time 300ms : echo 300 > alsintegtimesetup\n");
	pr_info("ALS integration time 350ms : echo 350 > alsintegtimesetup\n");
	pr_info("To read ALS integration time : cat alsintegtimesetup\n\n");

	pr_info("Example...to write 0x13 : echo 13 > alsmeasrateregsetup\n");
	pr_info("To read register ALS_MEAS (0x85) : cat alsmeasrateregsetup\n\n");
	/* address 0x85*/

	/* address 0x86*/
	pr_info("To read part ID : cat partid\n");
	pr_info("To read revision ID : cat revid\n");
	pr_info("To read PART_ID register (0x86) : cat partidreg\n\n");
	/* address 0x86*/

	/* address 0x87*/
	pr_info("To read manufacturing ID : cat manuid\n\n");
	/* address 0x87*/

	/* address 0x8C*/
	pr_info("Address 0x8C (ALS_PS_STATUS)\n");
	pr_info("To read PS data status : cat psdatastatus\n");
	pr_info("To read PS interrupt status : cat psinterruptstatus\n");
	pr_info("To read ALS data status : cat alsdatastatus\n");
	pr_info("To read ALS interrupt status : cat alsinterruptstatus\n");
	pr_info("To read ALS gain status : cat alsgainstatus\n");
	pr_info("To read ALS validity status : cat alsdatavaliditystatus\n");
	pr_info("To read register ALS_PS_STATUS (0x8C) : cat alspsstatusreg\n\n");
	/* address 0x8C*/

	/* address 0x88, 0x89, 0x8A, 0x8B*/
	pr_info("ALS raw and calculated data, address 0x88, 0x89, 0x8A, 0x8B\n");
	pr_info("To read raw and calculated ALS data : cat alsch0ch1rawcalc\n\n");
	/* address 0x88, 0x89, 0x8A, 0x8B*/

	/* address 0x94, 0x95*/
	pr_info("Example...to write 55 : echo 55 > setpsoffset\n");
	pr_info("To read back the offset value : cat setpsoffset\n\n");
	/* address 0x94, 0x95*/

	/* address 0x8F*/
	pr_info("Address 0x8F (INTERRUPT)\n");
	pr_info("INT output pin inactive : echo 0 > interruptmodesetup\n");
	pr_info("Only PS triggers interrupt : echo 1 > interruptmodesetup\n");
	pr_info("Only ALS triggers interrupt : echo 2 > interruptmodesetup\n");
	pr_info("Both ALS PS trigger interrupt : echo 3 > interruptmodesetup\n");
	pr_info("To read interrupt mode : cat interruptmodesetup\n\n");

	pr_info("INT output pin active low : echo 0 > interruptpolarsetup\n");
	pr_info("INT output pin active high : echo 1 > interruptpolarsetup\n");
	pr_info("To read interrupt pin polarity : cat interruptpolarsetup\n\n");

	pr_info("Example...to write 0x13 : echo 13 > interruptsetup\n");
	pr_info("To read register INTERRUPT (0x8F) : cat interruptsetup\n\n");
	/* address 0x8F*/

	/* address 0x9E*/
	pr_info("Address 0x9E (INTERRUPT PERSIST)\n");
	pr_info("Example...to write 0x13 : echo 13 > interruptpersistsetup\n");
	/* address 0x9E*/

	/* ALS threshold setting*/
	pr_info("To read the threshold values : cat dispalsthrerange\n\n");
	/* ALS threshold setting*/

	/* PS threshold setting*/
	pr_info("PS threshold setting 0x90, 0x91, 0x92, 0x93\n");
	pr_info("To read the threshold values : cat disppsthrerange\n\n");
	/* PS threshold setting*/

	return 0;
}
static DEVICE_ATTR(ltr559help, 0444, ltr559help_show, NULL);

static ssize_t ltr559_show_status(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	int status;
	int rdata;

	status = i2c_smbus_read_byte_data(client,ltr559_ALS_PS_STATUS);
	rdata = i2c_smbus_read_byte_data(client,ltr559_ALS_CONTR);

	pr_info("%s: LTR559_ENABLE_REG=%2d LTR559_STATUS_REG=%2d\n", __func__, rdata, status);

	return sprintf(buf, "%d\n", status);
}
static DEVICE_ATTR(status, S_IRUSR | S_IRGRP, ltr559_show_status, NULL);

/* show the crosstalk of ps_run_calibration */
static ssize_t ltr559_show_ps_run_calibration(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);
	return sprintf(buf, "%d\n", (int)data->ps_cal_cross_talk);
}

/* trigger the ps_calibration by writing anything in */
static ssize_t ltr559_store_ps_run_calibration(struct device *dev,
		struct device_attribute *attr, const char *buf, size_t count)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);

	/* start calibration */
	ltr559_ps_power_on_calibration(data, data->ps_factory_ct);

	return count;
}
static DEVICE_ATTR(ps_run_calibration,  0666, ltr559_show_ps_run_calibration, ltr559_store_ps_run_calibration);

static ssize_t ltr559_show_ps_cal_result(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);

	return sprintf(buf, "%d\n", (int)data->ps_cal_result);
}
static DEVICE_ATTR(ps_cal_result, S_IRUGO, ltr559_show_ps_cal_result, NULL);

static ssize_t ltr559_show_ps_default_threshold(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);

	return sprintf(buf, "%d %d\n", data->default_ps_lowthresh, data->default_ps_highthresh);
}

static ssize_t ltr559_store_ps_default_threshold(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);

	data->ps_highthresh = data->default_ps_lowthresh;
	data->ps_lowthresh = data->default_ps_highthresh;

	pr_info("%s: [piht][pilt] = [%d][%d]\n", __func__, data->ps_highthresh, data->ps_lowthresh);

	return count;
}
static DEVICE_ATTR(ps_default_threshold, S_IRUGO | S_IWUSR | S_IWGRP, ltr559_show_ps_default_threshold, ltr559_store_ps_default_threshold);

static ssize_t alsmodesetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_contr_readback(ALS_MODE_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_MODE_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);

	return ret;
}

static ssize_t alsmodesetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int param;
	int8_t ret;
	struct ltr559_data *ltr559 = sensor_info;

	sscanf(buf, "%d", &param);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = als_mode_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS mode setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(enable_als_sensor, 0664, alsmodesetup_show, alsmodesetup_store);

static ssize_t alsswresetsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_contr_readback(ALS_SWRT_RDBCK, &rdback_val, ltr559);

	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_SWRT_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);

	return ret;
}

static ssize_t alsswresetsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int param;
	int8_t ret;

	struct ltr559_data *ltr559 = sensor_info;

	sscanf(buf, "%d", &param);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = als_sw_reset_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS sw reset setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(alsswresetsetup, 0664, alsswresetsetup_show, alsswresetsetup_store);

static ssize_t alsgainsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_contr_readback(ALS_GAIN_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_GAIN_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);

	return ret;
}

static ssize_t alsgainsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];

	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
	} else if (count == 2) {
		param_temp[0] -= 48;
		param_temp[1] = 0;

		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count >= 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
	}

	param = ((param_temp[0] * 10) + param_temp[1]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = als_gain_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS gain setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}

static ssize_t alscontrsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_contr_readback(ALS_CONTR_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_CONTR_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);

	return ret;
}
static DEVICE_ATTR(alsgainsetup, 0664, alsgainsetup_show, alsgainsetup_store);

static ssize_t alscontrsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];

	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 48;
		param_temp[1] = 48;
	} else if (count == 2) {
		param_temp[1] = param_temp[0];
		param_temp[0] = 48;
	}

	if (param_temp[0] >= 65 && param_temp[0] <= 70)
		param_temp[0] -= 55;
	else if (param_temp[0] >= 97 && param_temp[0] <= 102)
		param_temp[0] -= 87;
	else if (param_temp[0] >= 48 && param_temp[0] <= 57)
		param_temp[0] -= 48;
	else
		param_temp[0] = 0;

	if (param_temp[1] >= 65 && param_temp[1] <= 70)
		param_temp[1] -= 55;
	else if (param_temp[1] >= 97 && param_temp[1] <= 102)
		param_temp[1] -= 87;
	else if (param_temp[1] >= 48 && param_temp[1] <= 57)
		param_temp[1] -= 48;
	else
		param_temp[1] = 0;

	param = ((param_temp[0] << 4) + (param_temp[1]));
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = als_contr_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS contr setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}

static DEVICE_ATTR(alscontrsetup, 0664, alscontrsetup_show, alscontrsetup_store);

static ssize_t psmodesetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_contr_readback(PS_MODE_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_MODE_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psmodesetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int param;
	int8_t ret;
	struct ltr559_data *ltr559 = sensor_info;

	sscanf(buf, "%d", &param);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_mode_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS mode setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(enable_ps_sensor, 0664, psmodesetup_show, psmodesetup_store);

static ssize_t psgainsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_contr_readback(PS_GAIN_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_GAIN_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psgainsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	uint8_t param;
	int8_t ret;
	int param_temp[2];

	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 2) {
		param_temp[0] = 0;
		param_temp[1] = 0;
	} else if (count >= 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
	}

	param = ((param_temp[0] * 10) + param_temp[1]);

	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_gain_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS gain setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psgainsetup, 0664, psgainsetup_show, psgainsetup_store);

static ssize_t pssatuindicasetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_contr_readback(PS_SATUR_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_SATUR_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t pssatuindicasetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int param;
	int8_t ret;
	struct ltr559_data *ltr559 = sensor_info;

	sscanf(buf, "%d", &param);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_satu_indica_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS saturation indicator setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(pssatuindicasetup, 0664, pssatuindicasetup_show, pssatuindicasetup_store);

static ssize_t pscontrsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_contr_readback(PS_CONTR_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_CONTR_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t pscontrsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 48;
		param_temp[1] = 48;
	} else if (count == 2) {
		param_temp[1] = param_temp[0];
		param_temp[0] = 48;
	}

	if (param_temp[0] >= 65 && param_temp[0] <= 70)
		param_temp[0] -= 55;
	else if (param_temp[0] >= 97 && param_temp[0] <= 102)
		param_temp[0] -= 87;
	else if (param_temp[0] >= 48 && param_temp[0] <= 57)
		param_temp[0] -= 48;
	else
		param_temp[0] = 0;

	if (param_temp[1] >= 65 && param_temp[1] <= 70)
		param_temp[1] -= 55;
	else if (param_temp[1] >= 97 && param_temp[1] <= 102)
		param_temp[1] -= 87;
	else if (param_temp[1] >= 48 && param_temp[1] <= 57)
		param_temp[1] -= 48;
	else
		param_temp[1] = 0;

	param = ((param_temp[0] << 4) + (param_temp[1]));
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_contr_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS contr setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(pscontrsetup, 0664, pscontrsetup_show, pscontrsetup_store);

static ssize_t psledcurrsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_led_readback(LED_CURR_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: LED_CURR_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psledcurrsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[3];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
	} else if (count == 2) {
		param_temp[0] -= 48;
		param_temp[1] = 0;
		param_temp[2] = 0;

		param_temp[2] = param_temp[0];
		param_temp[0] = 0;
		param_temp[1] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;

		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count > 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
	}

	param = ((param_temp[0] * 100) + (param_temp[1] * 10) + param_temp[2]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_ledCurrent_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED current setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psledcurrsetup, 0664, psledcurrsetup_show, psledcurrsetup_store);

static ssize_t psledcurrduty_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_led_readback(LED_CURR_DUTY_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: LED_CURR_DUTY_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psledcurrduty_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[3];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];

	if (count < 3) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;

		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count > 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
	}

	param = ((param_temp[0] * 100) + (param_temp[1] * 10) + param_temp[2]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_ledCurrDuty_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED curent duty setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psledcurrduty, 0664, psledcurrduty_show, psledcurrduty_store);

static ssize_t psledpulsefreqsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_led_readback(LED_PUL_FREQ_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: LED_PUL_FREQ_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psledpulsefreqsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[3];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];

	if (count < 3) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;

		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count > 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
	}

	param = ((param_temp[0] * 100) + (param_temp[1] * 10) + param_temp[2]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_ledPulseFreq_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED pulse frequency setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psledpulsefreqsetup, 0664, psledpulsefreqsetup_show, psledpulsefreqsetup_store);

static ssize_t psledsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_led_readback(PS_LED_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_LED_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psledsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 48;
		param_temp[1] = 48;
	} else if (count == 2) {
		param_temp[1] = param_temp[0];
		param_temp[0] = 48;
	}

	if (param_temp[0] >= 65 && param_temp[0] <= 70)
		param_temp[0] -= 55;
	else if (param_temp[0] >= 97 && param_temp[0] <= 102)
		param_temp[0] -= 87;
	else if (param_temp[0] >= 48 && param_temp[0] <= 57)
		param_temp[0] -= 48;
	else
		param_temp[0] = 0;

	if (param_temp[1] >= 65 && param_temp[1] <= 70)
		param_temp[1] -= 55;
	else if (param_temp[1] >= 97 && param_temp[1] <= 102)
		param_temp[1] -= 87;
	else if (param_temp[1] >= 48 && param_temp[1] <= 57)
		param_temp[1] -= 48;
	else
		param_temp[1] = 0;

	param = ((param_temp[0] << 4) + (param_temp[1]));
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_led_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psledsetup, 0664, psledsetup_show, psledsetup_store);

static ssize_t psledpulsecountsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_ledPulseCount_readback(&rdback_val, ltr559);
	if (ret < 0) {
 		dev_err(&ltr559->i2c_client->dev, "%s: PS LED pulse count readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psledpulsecountsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if ((count <= 1) || (count > 3)) {
		param_temp[0] = 0;
		param_temp[1] = 0;
	} else if (count == 2) {
		param_temp[0] -= 48;
		param_temp[1] = 0;

		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
	}

	param = ((param_temp[0] * 10) + param_temp[1]);
	if (param > 15)
		param = 15;

	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_ledPulseCount_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS LED pulse count setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psledpulsecountsetup, 0664, psledpulsecountsetup_show, psledpulsecountsetup_store);

static ssize_t psmeasratesetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_meas_rate_readback(&rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS meas rate readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t psmeasratesetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint16_t param;
	int param_temp[4];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];

	if (count <= 2) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;

		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count > 4) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
	}

	param = ((param_temp[0] * 1000) + (param_temp[1] * 100) +
				(param_temp[2] * 10) + param_temp[3]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = ps_meas_rate_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS measurement rate setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(psmeasratesetup, 0664, psmeasratesetup_show, psmeasratesetup_store);

static ssize_t alsmeasratesetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_meas_rate_readback(ALS_MEAS_RPT_RATE_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_MEAS_RPT_RATE_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf,PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t alsmeasratesetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint16_t param;
	int param_temp[4];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];

	if (count <= 2) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;

		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count > 4) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
	}

	param = ((param_temp[0] * 1000) + (param_temp[1] * 100) +
				(param_temp[2] * 10) + param_temp[3]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);
	ret = als_meas_rate_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS measurement rate setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(alsmeasratesetup, 0664, alsmeasratesetup_show, alsmeasratesetup_store);

static ssize_t alsintegtimesetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_meas_rate_readback(ALS_INTEG_TM_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_INTEG_TM_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t alsintegtimesetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint16_t param;
	int param_temp[3];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];

	if (count <= 2) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
	} else if (count == 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;

		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count > 3) {
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
	}

	param = ((param_temp[0] * 100) + (param_temp[1] * 10) + param_temp[2]);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = als_integ_time_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS integration time setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(alsintegtimesetup, 0664, alsintegtimesetup_show, alsintegtimesetup_store);

static ssize_t alsmeasrateregsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_meas_rate_readback(ALS_MEAS_RATE_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_MEAS_RATE_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t alsmeasrateregsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 48;
		param_temp[1] = 48;
	} else if (count == 2) {
		param_temp[1] = param_temp[0];
		param_temp[0] = 48;
	}

	if (param_temp[0] >= 65 && param_temp[0] <= 70)
		param_temp[0] -= 55;
	else if (param_temp[0] >= 97 && param_temp[0] <= 102)
		param_temp[0] -= 87;
	else if (param_temp[0] >= 48 && param_temp[0] <= 57)
		param_temp[0] -= 48;
	else
		param_temp[0] = 0;

	if (param_temp[1] >= 65 && param_temp[1] <= 70)
		param_temp[1] -= 55;
	else if (param_temp[1] >= 97 && param_temp[1] <= 102)
		param_temp[1] -= 87;
	else if (param_temp[1] >= 48 && param_temp[1] <= 57)
		param_temp[1] -= 48;
	else
		param_temp[1] = 0;

	param = ((param_temp[0] << 4) + (param_temp[1]));
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = als_meas_rate_reg_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS meas rate register setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(alsmeasrateregsetup, 0664, alsmeasrateregsetup_show, alsmeasrateregsetup_store);

static ssize_t partid_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = part_ID_reg_readback(PART_NUM_ID_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PART_NUM_ID_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(partid, 0444, partid_show, NULL);

static ssize_t revid_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = part_ID_reg_readback(REVISION_ID_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: REVISION_ID_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(revid, 0444, revid_show, NULL);

static ssize_t partidreg_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = part_ID_reg_readback(PART_ID_REG_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PART_ID_REG_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(partidreg, 0444, partidreg_show, NULL);

static ssize_t manuid_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = manu_ID_reg_readback(&rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Manufacturing ID readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(manuid, 0444, manuid_show, NULL);

static ssize_t psdatastatus_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(PS_DATA_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_DATA_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(psdatastatus, 0444, psdatastatus_show, NULL);

static ssize_t psinterruptstatus_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(PS_INTERR_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS_INTERR_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(psinterruptstatus, 0444, psinterruptstatus_show, NULL);

static ssize_t alsdatastatus_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(ALS_DATA_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_DATA_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(alsdatastatus, 0444, alsdatastatus_show, NULL);

static ssize_t alsinterruptstatus_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(ALS_INTERR_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_INTERR_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(alsinterruptstatus, 0444, alsinterruptstatus_show, NULL);

static ssize_t alsgainstatus_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(ALS_GAIN_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_GAIN_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(alsgainstatus, 0444, alsgainstatus_show, NULL);

static ssize_t alsdatavaliditystatus_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(ALS_VALID_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_VALID_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(alsdatavaliditystatus, 0444, alsdatavaliditystatus_show, NULL);

static ssize_t alspsstatusreg_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ps_status_reg(ALS_PS_STATUS_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS_PS_STATUS_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}
static DEVICE_ATTR(alspsstatusreg, 0444, alspsstatusreg_show, NULL);

static ssize_t alsch0ch1rawcalc_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint16_t rdback_val1 = 0, rdback_val2 = 0, rdback_val3 = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_ch0ch1raw_calc_readback(&rdback_val1, &rdback_val2, &rdback_val3, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS CH0 CH1 Calc reading readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d %d %d\n", rdback_val1, rdback_val2, rdback_val3);
	return ret;
}
static DEVICE_ATTR(alsch0ch1rawcalc, 0444, alsch0ch1rawcalc_show, NULL);

static ssize_t setpsoffset_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint16_t rdback_val;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_offset_readback(&rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS offset readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t setpsoffset_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint16_t ps_offset = 0;
	uint8_t param_temp[4];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
	} else if (count == 2) { /* 1 digit*/
		param_temp[0] -= 48;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[0];
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 3) { /* 2 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) { /* 3 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;

		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count >= 5) { /* 4 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
	}

	ps_offset = ((param_temp[0] * 1000) + (param_temp[1] * 100) +
					(param_temp[2] * 10) + param_temp[3]);
	if (ps_offset > 1023)
		ps_offset = 1023;

	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, ps_offset);

	ret = ps_offset_setup(ps_offset, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: set ps offset Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(setpsoffset, 0664, setpsoffset_show, setpsoffset_store);

static ssize_t interruptmodesetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = interrupt_readback(INT_MODE_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: INT_MODE_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t interruptmodesetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int param;
	int8_t ret;
	struct ltr559_data *ltr559 = sensor_info;

	sscanf(buf, "%d", &param);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = interrupt_mode_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: interrupt mode setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(interruptmodesetup, 0664, interruptmodesetup_show, interruptmodesetup_store);

static ssize_t interruptpolarsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = interrupt_readback(INT_POLAR_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: INT_POLAR_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t interruptpolarsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int param;
	int8_t ret;
	struct ltr559_data *ltr559 = sensor_info;

	sscanf(buf, "%d", &param);
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = interrupt_polarity_setup((uint8_t)param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: interrupt polarity setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(interruptpolarsetup, 0664, interruptpolarsetup_show, interruptpolarsetup_store);

static ssize_t interruptsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = interrupt_readback(INT_INTERRUPT_RDBCK, &rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: INT_INTERRUPT_RDBCK Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t interruptsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint8_t param;
	int param_temp[2];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 48;
		param_temp[1] = 48;
	} else if (count == 2) {
		param_temp[1] = param_temp[0];
		param_temp[0] = 48;
	}

	if (param_temp[0] >= 65 && param_temp[0] <= 70)
		param_temp[0] -= 55;
	else if (param_temp[0] >= 97 && param_temp[0] <= 102)
		param_temp[0] -= 87;
	else if (param_temp[0] >= 48 && param_temp[0] <= 57)
		param_temp[0] -= 48;
	else
		param_temp[0] = 0;

	if (param_temp[1] >= 65 && param_temp[1] <= 70)
		param_temp[1] -= 55;
	else if (param_temp[1] >= 97 && param_temp[1] <= 102)
		param_temp[1] -= 87;
	else if (param_temp[1] >= 48 && param_temp[1] <= 57)
		param_temp[1] -= 48;
	else
		param_temp[1] = 0;

	param = ((param_temp[0] << 4) + (param_temp[1]));
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, param);

	ret = interrupt_setup(param, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: interrupt setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(interruptsetup, 0664, interruptsetup_show, interruptsetup_store);

static ssize_t interruptpersistsetup_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint8_t rdback_val = 0;
	struct ltr559_data *ltr559 = sensor_info;

	ret = interrupt_prst_readback(&rdback_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Interrupt persist readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d\n", rdback_val);
	return ret;
}

static ssize_t interruptpersistsetup_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret = 0;
	uint8_t prst_val;
	int param_temp[2];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];

	if (count <= 1) {
		param_temp[0] = 48;
		param_temp[1] = 48;
	} else if (count == 2) {
		param_temp[1] = param_temp[0];
		param_temp[0] = 48;
	}

	if (param_temp[0] >= 65 && param_temp[0] <= 70)
		param_temp[0] -= 55;
	else if (param_temp[0] >= 97 && param_temp[0] <= 102)
		param_temp[0] -= 87;
	else if (param_temp[0] >= 48 && param_temp[0] <= 57)
		param_temp[0] -= 48;
	else
		param_temp[0] = 0;

	if (param_temp[1] >= 65 && param_temp[1] <= 70)
		param_temp[1] -= 55;
	else if (param_temp[1] >= 97 && param_temp[1] <= 102)
		param_temp[1] -= 87;
	else if (param_temp[1] >= 48 && param_temp[1] <= 57)
		param_temp[1] -= 48;
	else
		param_temp[1] = 0;

	prst_val = ((param_temp[0] << 4) + (param_temp[1]));
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, prst_val);

	/*ret = interrupt_persist_setup(als_or_ps, prst_val, ltr559);*/
	ret = interrupt_persist_setup(prst_val, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Interrupt persist setup Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(interruptpersistsetup, 0664, interruptpersistsetup_show, interruptpersistsetup_store);


static ssize_t setalslothrerange_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	int lo_thr = 0;
	uint8_t param_temp[5];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];
	param_temp[4] = buf[4];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
		param_temp[4] = 0;
	} else if (count == 2) { /* 1 digit*/
		param_temp[0] -= 48;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
		param_temp[4] = 0;

		param_temp[4] = param_temp[0];
		param_temp[3] = 0;
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 3) { /*2 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;
		param_temp[4] = 0;

		param_temp[4] = param_temp[1];
		param_temp[3] = param_temp[0];
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) { /* 3 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;
		param_temp[4] = 0;

		param_temp[4] = param_temp[2];
		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 5) { /* 4 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
		param_temp[4] = 0;

		param_temp[4] = param_temp[3];
		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count >= 6) { /* 5 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
		param_temp[4] -= 48;
	}

	lo_thr = ((param_temp[0] * 10000) + (param_temp[1] * 1000) +
		(param_temp[2] * 100) + (param_temp[3] * 10) + param_temp[4]);
	if (lo_thr > 65535)
		lo_thr = 65535;
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, lo_thr);

	ret = set_als_range((uint16_t)lo_thr, 0, LO_LIMIT);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: set ALS lo threshold Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(setalslothrerange, 0220, NULL, setalslothrerange_store);

static ssize_t setalshithrerange_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	int hi_thr = 0;
	uint8_t param_temp[5];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];
	param_temp[4] = buf[4];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
		param_temp[4] = 0;
	} else if (count == 2) { /* 1 digit*/
		param_temp[0] -= 48;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
		param_temp[4] = 0;

		param_temp[4] = param_temp[0];
		param_temp[3] = 0;
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 3) { /* 2 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;
		param_temp[4] = 0;

		param_temp[4] = param_temp[1];
		param_temp[3] = param_temp[0];
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) { /* 3 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;
		param_temp[4] = 0;

		param_temp[4] = param_temp[2];
		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 5) { /* 4 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
		param_temp[4] = 0;

		param_temp[4] = param_temp[3];
		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count >= 6) { /* 5 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
		param_temp[4] -= 48;
	}

	hi_thr = ((param_temp[0] * 10000) + (param_temp[1] * 1000) +
	(param_temp[2] * 100) + (param_temp[3] * 10) + param_temp[4]);
	if (hi_thr > 65535)
		hi_thr = 65535;
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, hi_thr);

	ret = set_als_range(0, (uint16_t)hi_thr, HI_LIMIT);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: set ALS hi threshold Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(setalshithrerange, 0220, NULL, setalshithrerange_store);

static ssize_t dispalsthrerange_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint16_t rdback_lo, rdback_hi;
	struct ltr559_data *ltr559 = sensor_info;

	ret = als_range_readback(&rdback_lo, &rdback_hi, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS threshold range readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d %d\n", rdback_lo, rdback_hi);
	return ret;
}
static DEVICE_ATTR(dispalsthrerange, 0444, dispalsthrerange_show, NULL);

static ssize_t setpslothrerange_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint16_t lo_thr = 0;
	uint8_t param_temp[4];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
	} else if (count == 2) { /* 1 digit*/
		param_temp[0] -= 48;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[0];
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 3) { /* 2 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) { /* 3 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;

		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count >= 5) { /* 4 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
	}

	lo_thr = ((param_temp[0] * 1000) + (param_temp[1] * 100) +
				(param_temp[2] * 10) + param_temp[3]);
	if (lo_thr > 2047)
		lo_thr = 2047;
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, lo_thr);

	ret = set_ps_range(lo_thr, 0, LO_LIMIT, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: set PS lo threshold Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(setpslothrerange, 0220, NULL, setpslothrerange_store);

static ssize_t setpshithrerange_store(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	int8_t ret;
	uint16_t hi_thr = 0;
	uint8_t param_temp[4];
	struct ltr559_data *ltr559 = sensor_info;

	param_temp[0] = buf[0];
	param_temp[1] = buf[1];
	param_temp[2] = buf[2];
	param_temp[3] = buf[3];

	if (count <= 1) {
		param_temp[0] = 0;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;
	} else if (count == 2) { /* 1 digit*/
		param_temp[0] -= 48;
		param_temp[1] = 0;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[0];
		param_temp[2] = 0;
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 3) { /* 2 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] = 0;
		param_temp[3] = 0;

		param_temp[3] = param_temp[1];
		param_temp[2] = param_temp[0];
		param_temp[1] = 0;
		param_temp[0] = 0;
	} else if (count == 4) { /* 3 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] = 0;

		param_temp[3] = param_temp[2];
		param_temp[2] = param_temp[1];
		param_temp[1] = param_temp[0];
		param_temp[0] = 0;
	} else if (count >= 5) { /* 4 digits*/
		param_temp[0] -= 48;
		param_temp[1] -= 48;
		param_temp[2] -= 48;
		param_temp[3] -= 48;
	}

	hi_thr = ((param_temp[0] * 1000) + (param_temp[1] * 100) +
				(param_temp[2] * 10) + param_temp[3]);
	if (hi_thr > 2047)
			hi_thr = 2047;
	dev_dbg(&ltr559->i2c_client->dev, "%s: store value = %d\n", __func__, hi_thr);

	ret = set_ps_range(0, hi_thr, HI_LIMIT, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: set PS hi threshold Fail...\n", __func__);
		return -EPERM;
	}

	return count;
}
static DEVICE_ATTR(setpshithrerange, 0220, NULL, setpshithrerange_store);

static ssize_t disppsthrerange_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int8_t ret = 0;
	uint16_t rdback_lo, rdback_hi;
	struct ltr559_data *ltr559 = sensor_info;

	ret = ps_range_readback(&rdback_lo, &rdback_hi, ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS threshold range readback Fail...\n", __func__);
		return -EPERM;
	}

	ret = snprintf(buf, PAGE_SIZE, "%d %d\n", rdback_lo, rdback_hi);
	return ret;
}
static DEVICE_ATTR(disppsthrerange, 0444, disppsthrerange_show, NULL);

static ssize_t ltr559_reg_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	int i, len = 0;
	int reg[] = {0x80,0x81,0x82,0x83,0x84,0x85,0x86,0x87,0x88,0x89,0x8a,0x8b,0x8c,0x8d,0x8e,
		0x8f,0x90,0x91,0x92,0x93,0x94,0x95,0x97,0x98,0x99,0x9a,0x9e,0xA0};
	uint8_t buffer[4];
	
	for (i=0;i<28;i++)
	{
		buffer[0]=reg[i];
		I2C_Read(buffer,1);
		len += snprintf(buf+len,PAGE_SIZE-len, "reg:0x%04X value:0x%04X\n",reg[i],buffer[0]);
	}
	return len;  
}

static ssize_t ltr559_reg_store(struct device *dev, struct device_attribute *attr, const char *buf,size_t count)
{
  	int ret,value;
	uint8_t buffer[4];
	unsigned int reg;
	struct ltr559_data *ltr559 = sensor_info;

	if(!sensor_info)
	{
		dev_dbg(&ltr559->i2c_client->dev,"ltr559_obj is null!!\n");
		return 0;
	}
	
	if(2 == sscanf(buf, "%x %x ", (unsigned int *)&reg, (unsigned int *)&value))
	{ 
		buffer[0]=reg;
		buffer[1]=value;
		I2C_Read(buffer,1);
		dev_dbg(&ltr559->i2c_client->dev,"before write reg: %d, reg_value = %d  write value=%d\n", reg,buffer[0],value);
		buffer[0]=reg;
		buffer[1]=value;
		ret=I2C_Write(buffer,2);
		I2C_Read(buffer,1);
		dev_dbg(&ltr559->i2c_client->dev,"after write reg: %d, reg_value = %d\n", reg,buffer[0]);
	}
	else
		dev_dbg(&ltr559->i2c_client->dev,"invalid content: '%s', length = %d\n", buf, count);

	return count;   
}
static DEVICE_ATTR(ltr559_reg, 0666, ltr559_reg_show, ltr559_reg_store);

static void sysfs_register_device(struct i2c_client *client)
{
	int rc = 0;

	rc += device_create_file(&client->dev, &dev_attr_als_adc);
	rc += device_create_file(&client->dev, &dev_attr_ps_adc);
	rc += device_create_file(&client->dev, &dev_attr_psadcsaturationBit);
	rc += device_create_file(&client->dev, &dev_attr_ltr559help);
	rc += device_create_file(&client->dev, &dev_attr_ltr559_reg);
	rc += device_create_file(&client->dev, &dev_attr_status);
	rc += device_create_file(&client->dev, &dev_attr_ps_run_calibration);
	rc += device_create_file(&client->dev, &dev_attr_ps_default_threshold);
	rc += device_create_file(&client->dev, &dev_attr_ps_cal_result);
	rc += device_create_file(&client->dev, &dev_attr_enable_als_sensor);
	rc += device_create_file(&client->dev, &dev_attr_alsswresetsetup);
	rc += device_create_file(&client->dev, &dev_attr_alsgainsetup);
	rc += device_create_file(&client->dev, &dev_attr_alscontrsetup);
	rc += device_create_file(&client->dev, &dev_attr_enable_ps_sensor);
	rc += device_create_file(&client->dev, &dev_attr_psgainsetup);
	rc += device_create_file(&client->dev, &dev_attr_pssatuindicasetup);
	rc += device_create_file(&client->dev, &dev_attr_pscontrsetup);
	rc += device_create_file(&client->dev, &dev_attr_psledcurrsetup);
	rc += device_create_file(&client->dev, &dev_attr_psledcurrduty);
	rc += device_create_file(&client->dev, &dev_attr_psledpulsefreqsetup);
	rc += device_create_file(&client->dev, &dev_attr_psledsetup);
	rc += device_create_file(&client->dev, &dev_attr_psledpulsecountsetup);
	rc += device_create_file(&client->dev, &dev_attr_psmeasratesetup);
	rc += device_create_file(&client->dev, &dev_attr_alsmeasratesetup);
	rc += device_create_file(&client->dev, &dev_attr_alsintegtimesetup);
	rc += device_create_file(&client->dev, &dev_attr_alsmeasrateregsetup);
	rc += device_create_file(&client->dev, &dev_attr_partid);
	rc += device_create_file(&client->dev, &dev_attr_revid);
	rc += device_create_file(&client->dev, &dev_attr_partidreg);
	rc += device_create_file(&client->dev, &dev_attr_manuid);
	rc += device_create_file(&client->dev, &dev_attr_psdatastatus);
	rc += device_create_file(&client->dev, &dev_attr_psinterruptstatus);
	rc += device_create_file(&client->dev, &dev_attr_alsdatastatus);
	rc += device_create_file(&client->dev, &dev_attr_alsinterruptstatus);
	rc += device_create_file(&client->dev, &dev_attr_alsgainstatus);
	rc += device_create_file(&client->dev, &dev_attr_alsdatavaliditystatus);
	rc += device_create_file(&client->dev, &dev_attr_alspsstatusreg);
	rc += device_create_file(&client->dev, &dev_attr_alsch0ch1rawcalc);
	rc += device_create_file(&client->dev, &dev_attr_setpsoffset);
	rc += device_create_file(&client->dev, &dev_attr_interruptmodesetup);
	rc += device_create_file(&client->dev, &dev_attr_interruptpolarsetup);
	rc += device_create_file(&client->dev, &dev_attr_interruptsetup);
	rc += device_create_file(&client->dev, &dev_attr_interruptpersistsetup);
	rc += device_create_file(&client->dev, &dev_attr_setalslothrerange);
	rc += device_create_file(&client->dev, &dev_attr_setalshithrerange);
	rc += device_create_file(&client->dev, &dev_attr_dispalsthrerange);
	rc += device_create_file(&client->dev, &dev_attr_setpslothrerange);
	rc += device_create_file(&client->dev, &dev_attr_setpshithrerange);
	rc += device_create_file(&client->dev, &dev_attr_disppsthrerange);

	if (rc)
		dev_err(&client->dev, "%s Unable to create sysfs files\n", __func__);
	else
		dev_dbg(&client->dev, "%s Created sysfs files\n", __func__);
}

static int als_input_setup(struct ltr559_data *ltr559)
{
	int ret;

	ltr559->als_input_dev = input_allocate_device();
	if (!ltr559->als_input_dev) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Input Allocate Device Fail...\n", __func__);
		return -ENOMEM;
	}
	
	ltr559->als_input_dev->name = "light";
	ltr559->als_input_dev->dev.parent = &ltr559->i2c_client->dev;
	ltr559->als_input_dev->id.bustype = BUS_I2C;
	set_bit(EV_ABS, ltr559->als_input_dev->evbit);
	input_set_abs_params(ltr559->als_input_dev, ABS_MISC, ALS_MIN_MEASURE_VAL, ALS_MAX_MEASURE_VAL, 0, 0);

	ret = input_register_device(ltr559->als_input_dev);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Register Input Device Fail...\n", __func__);
		goto err_als_register_input_device;
	}

	return ret;

err_als_register_input_device:
	input_free_device(ltr559->als_input_dev);

	return ret;
}

static int ps_input_setup(struct ltr559_data *ltr559)
{
	int ret;

	ltr559->ps_input_dev = input_allocate_device();
	if (!ltr559->ps_input_dev) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS Input Allocate Device Fail...\n", __func__);
		return -ENOMEM;
	}

	ltr559->ps_input_dev->dev.parent = &ltr559->i2c_client->dev;
	ltr559->ps_input_dev->id.bustype = BUS_I2C;
	ltr559->ps_input_dev->name = "proximity";
	set_bit(EV_ABS, ltr559->ps_input_dev->evbit);
	input_set_abs_params(ltr559->ps_input_dev, ABS_DISTANCE, PS_MIN_MEASURE_VAL, PS_MAX_MEASURE_VAL, 0, 0);

	ret = input_register_device(ltr559->ps_input_dev);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS Register Input Device Fail...\n", __func__);
		goto err_ps_register_input_device;
	}

	return ret;

err_ps_register_input_device:
	input_free_device(ltr559->ps_input_dev);

	return ret;
}

static int _check_part_id(struct ltr559_data *ltr559)
{
	int ret;
	uint8_t buffer[2];

	buffer[0] = ltr559_PART_ID;
	ret = I2C_Read(buffer, 1);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Read failure :0x%02X", __func__, buffer[0]);
		return -EPERM;
	}

	chip_id = buffer[0]; // lijiangshuo add for proc infor 20161012

	if (buffer[0] != PARTID) {
		dev_err(&ltr559->i2c_client->dev,
			"%s: Part failure miscompare act:0x%02x exp:0x%02x\n",__func__, buffer[0], PARTID);
		return -ENOENT;
	}

	return 0;
}

static int ltr559_init_device(struct ltr559_data *ltr559)
{
	int ret = 0;
	
	/* Reset the devices */
	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_ALS_CONTR, ALS_SW_RESET);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS reset fail...\n", __func__);
		goto err_out1;
	}

	ret = _ltr559_set_bit(ltr559->i2c_client, CLR_BIT, ltr559_PS_CONTR, PS_MODE_ACTIVE);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS reset fail...\n", __func__);
		goto err_out1;
	}

	mdelay(20);
	dev_dbg(&ltr559->i2c_client->dev, "%s: Reset ltr559 device\n", __func__);

/* Set count of measurements outside data range before interrupt is generated */
	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT_PRST, 0x01);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Set Persist Fail...\n", __func__);
		goto err_out2;
	}

	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT_PRST, 0x10);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS Set Persist Fail...\n", __func__);
		goto err_out2;
	}
	dev_dbg(&ltr559->i2c_client->dev, "%s: Set ltr559 persists\n", __func__);

	/* Enable PS interrupts only on the device and clear only when status is read */
	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT, INT_MODE_PS_TRIG);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Enabled interrupts failed...\n", __func__);
		goto err_out2;
	}
	dev_dbg(&ltr559->i2c_client->dev, "%s Enabled interrupt to device\n", __func__);

	/* Turn on ALS and PS */
	ret = als_enable_init(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Unable to enable ALS", __func__);
		goto err_out2;
	}

	ret = ps_enable_init(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Unable to enable PS", __func__);
		goto err_out2;
	}

	return ret;

err_out2:
	free_irq(ltr559->irq, ltr559);
	gpio_free(ltr559->gpio_int_no);
err_out1:
	dev_err(&ltr559->i2c_client->dev, "%s Unable to setup device\n", __func__);
	return ret;
}

static int ltr559_init_setup(struct ltr559_data *ltr559)
{
	int ret = 0;
	
	/* Reset the devices */
	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_ALS_CONTR, ALS_SW_RESET);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS reset fail...\n", __func__);
		goto err_out1;
	}

	ret = _ltr559_set_bit(ltr559->i2c_client, CLR_BIT, ltr559_PS_CONTR, PS_MODE_ACTIVE);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS reset fail...\n", __func__);
		goto err_out1;
	}

	mdelay(20);
	dev_dbg(&ltr559->i2c_client->dev, "%s: Reset ltr559 device\n", __func__);

	/* Do another part read to ensure we have exited reset */
	if (_check_part_id(ltr559) < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Part ID Read Fail after reset...\n", __func__);
		goto err_out1;
	}

	ret = ltr559_setup_irq(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: GPIO Request Fail...\n", __func__);
		goto err_out1;
	}
	dev_dbg(&ltr559->i2c_client->dev, "%s Requested interrupt\n", __func__);

/* Set count of measurements outside data range before interrupt is generated */
	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT_PRST, 0x01);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Set Persist Fail...\n", __func__);
		goto err_out2;
	}

	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT_PRST, 0x10);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS Set Persist Fail...\n", __func__);
		goto err_out2;
	}
	dev_dbg(&ltr559->i2c_client->dev, "%s: Set ltr559 persists\n", __func__);

	/* Enable interrupts on the device and clear only when status is read */
	ret = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT, INT_MODE_PS_TRIG);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Enabled interrupts failed...\n", __func__);
		goto err_out2;
	}
	dev_dbg(&ltr559->i2c_client->dev, "%s Enabled interrupt to device\n", __func__);

	ret = set_ps_range(ltr559->ps_lowthresh, ltr559->ps_highthresh, LO_N_HI_LIMIT, ltr559);

	/* Turn on ALS and PS */
	ret = als_enable_init(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Unable to enable ALS", __func__);
		goto err_out2;
	}

	ret = ps_enable_init(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s Unable to enable PS", __func__);
		goto err_out2;
	}

	return ret;

err_out2:
	free_irq(ltr559->irq, ltr559);
	gpio_free(ltr559->gpio_int_no);
err_out1:
	dev_err(&ltr559->i2c_client->dev, "%s Unable to setup device\n", __func__);
	return ret;
}

/* Note: only get the calibration crosstalk, without setting registers */
static unsigned int ltr559_ps_get_calibration_crosstalk(struct ltr559_data *ltr559)
{
	int i = 0, ps_raw_data, ps_data_sum = 0;
	uint8_t als_ps_status, buffer[2]; 
	struct ltr559_platform_data *pdata = ltr559->platform_data;
	int rc = 0, power_changed = 0;

	if(ltr559->enable_ps_sensor==0)
	{
		if(ltr559->power_on == 0) // now power off
		{
			if (pdata->power_on)
				pdata->power_on(true);
			power_changed = 1;
		}
		
		rc = _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT, INT_MODE_00);
		rc += ps_contr_setup(0x03, ltr559);
		if (rc < 0) {
			dev_err(&ltr559->i2c_client->dev,"%s: 1 PS Register Setting Fail...\n", __func__);
			return rc;
		}
	}
	else // ltr559->enable_ps_sensor = 1
	{
		rc = ps_contr_setup(0x00, ltr559);
		rc += _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT, INT_MODE_00);
		rc += ps_contr_setup(0x03, ltr559);
		if (rc < 0) {
			dev_err(&ltr559->i2c_client->dev,"%s: 2 PS Register Setting Fail...\n", __func__);
			return rc;
		}
	}

	mdelay(10);
	
	while(i < PS_CAL_NUM) {
		mdelay(10);

		buffer[0] = ltr559_ALS_PS_STATUS;
		I2C_Read(buffer, 1);
		als_ps_status = buffer[0];
		if((als_ps_status & 0x1) == 1) // ps new data
		{
			ps_raw_data = i2c_smbus_read_word_data(ltr559->i2c_client, ltr559_PS_DATA_0);
			printk("%s raw_data[%d]=%d\n", __func__, i, ps_raw_data);

			if(ps_raw_data != 0)
			{
				dev_dbg(&ltr559->i2c_client->dev, "ps_cal data = %d\n", ps_raw_data);
				ps_data_sum += ps_raw_data;
				i++;
			}
			else
				printk("%s ps_raw_data = 0! Unbelievable!!", __func__);
		}
	}
	ltr559->ps_cal_cross_talk =  ps_data_sum / PS_CAL_NUM; 

	if(ltr559->enable_ps_sensor==0)
	{
		if(power_changed == 1)
		{
			if (pdata->power_on)
				pdata->power_on(false);
		} else {
			rc = ps_contr_setup(0x00, ltr559);
			rc += _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT, INT_MODE_PS_TRIG);
			if (rc < 0) {
				dev_err(&ltr559->i2c_client->dev,"%s: 3 PS Register Setting Fail...\n", __func__);
				return rc;
			}
		}
	}
	else // ltr559->enable_ps_sensor = 1
	{
		rc = ps_contr_setup(0x00, ltr559);
		rc += _ltr559_set_bit(ltr559->i2c_client, SET_BIT, ltr559_INTERRUPT, INT_MODE_PS_TRIG);
		rc += ps_contr_setup(0x03, ltr559);
		if (rc < 0) {
			dev_err(&ltr559->i2c_client->dev,"%s: 4 PS Register Setting Fail...\n", __func__);
			return rc;
		}
	}
	
	return ltr559->ps_cal_cross_talk;
}

/* check the ps_cal_crosstalk is proper 
 * ps_avg: the ps_cal_crosstalk to be checked
 * value: number to be compared. not used in factory_cal, set to the factory_cal_ct when start-up calibration
 * type: cal type: factory or start-up or call
*/
static void ltr559_ps_set_calibration_result(struct ltr559_data *ltr559, u16 ps_avg, u16 value, int type)
{
	uint16_t ps_highthresh, ps_lowthresh;
	int current_ct = ltr559->ps_highthresh - ltr559->ps_3cm_delta;
		
	ltr559->ps_cal_result = 1;
	ps_highthresh= ps_avg + ltr559->ps_3cm_delta;
	ps_lowthresh = ps_avg + ltr559->ps_5cm_delta;
	
	switch(type)
	{
	case PS_CAL_FACTORY: // factory cal absolutely no shelter, need to decide wether is out of range
		if((ps_avg >= PS_MAX_MEASURE_VAL) || (ps_highthresh >= PS_MAX_MEASURE_VAL))
		{
			printk("%s too big ps_cal_crosstalk %d. No factory calibration done!\n", __func__, ps_avg);
			ltr559->ps_cal_result = 2;
		}
		break;
	case PS_CAL_STARTUP: // startup cal, compare ps_avg with ps_factory_cal_value
		if(((value > 0)&&(ps_avg > value)&&((ps_avg - value) > ltr559->power_on_cal_max_diff)) 
			|| ((value == 0)&&(ps_avg > ltr559->power_on_max_ct)))
		{
			ltr559->ps_cal_result = 0;
			ltr559->ps_highthresh = value + ltr559->ps_3cm_delta;
			ltr559->ps_lowthresh = value + ltr559->ps_5cm_delta;
			printk("%s ps_cal_startup failed! ps_avg %d exceed %d too much!\n", __func__, ps_avg, value);
		}
		break;
	case PS_CAL_CALL: // call cal, compare ps_avg with current-used value. not used on Qualcom platform
		if((ps_avg > current_ct)&&((ps_avg - current_ct) > ltr559->call_cal_max_diff))
		{
			ltr559->ps_cal_result = 0;
			printk("%s ps_avg %d exceed the start up cal value %d too much(%d)!\n",
				__func__, ps_avg, current_ct, (ps_avg - current_ct));
		}
		break;
	default:
		printk("%s with wrong type %d\n!", __func__, type);
		ltr559->ps_cal_result = 0;
		break;
	}

	if(ltr559->ps_cal_result == 1)
	{
		ltr559->ps_highthresh = ps_highthresh;
		ltr559->ps_lowthresh = ps_lowthresh;
	}
	printk("%s out. cal_result=%d ht=%d lt=%d\n", __func__, 
		ltr559->ps_cal_result, ltr559->ps_highthresh, ltr559->ps_lowthresh);
}

static void ltr559_ps_call_calibration(struct ltr559_data *ltr559)
{
	mutex_lock(&ltr559->ps_cal_mutex);
	ltr559_ps_get_calibration_crosstalk(ltr559);
	ltr559_ps_set_calibration_result(ltr559, ltr559->ps_cal_cross_talk, 0, PS_CAL_CALL);
	set_ps_range(ltr559->ps_lowthresh, ltr559->ps_highthresh, LO_N_HI_LIMIT, ltr559);
	mutex_unlock(&ltr559->ps_cal_mutex);
	printk("%s ct=%d lowthresh=%d highthres=%d cal_result=%d\n", __func__, 
		ltr559->ps_cal_cross_talk, ltr559->ps_lowthresh, ltr559->ps_highthresh, ltr559->ps_cal_result);
}

static void ltr559_ps_power_on_calibration(struct ltr559_data *ltr559, int value)
{
	mutex_lock(&ltr559->ps_cal_mutex);
	ltr559_ps_get_calibration_crosstalk(ltr559);
	ltr559_ps_set_calibration_result(ltr559, ltr559->ps_cal_cross_talk, value, PS_CAL_STARTUP);
	set_ps_range(ltr559->ps_lowthresh ,ltr559->ps_highthresh, LO_N_HI_LIMIT, ltr559);
	mutex_unlock(&ltr559->ps_cal_mutex);
	printk("%s ct=%d lowthresh=%d highthres=%d cal_result=%d\n", __func__, 
		ltr559->ps_cal_cross_talk, ltr559->ps_lowthresh, ltr559->ps_highthresh, ltr559->ps_cal_result);
}

/* factory ps calibration, make sure no any shelter above the p-sensor window */
static int ltr559_ps_calibrate(struct sensors_classdev *sensors_cdev, int axis, int apply_now)
{
	struct ltr559_data *ltr559 = container_of(sensors_cdev, struct ltr559_data, ps_cdev);
	mutex_lock(&ltr559->ps_cal_mutex);

	ltr559_ps_get_calibration_crosstalk(ltr559);
	ltr559_ps_set_calibration_result(ltr559, ltr559->ps_cal_cross_talk, 0, PS_CAL_FACTORY);

	if(ltr559->ps_cal_result == 1)
	{
		ltr559->ps_cal_params[0] = ltr559->ps_highthresh;
		ltr559->ps_cal_params[1] = ltr559->ps_lowthresh;
		ltr559->ps_cal_params[2] = ltr559->ps_cal_cross_talk;
	}
	printk("%s result is %d,%d,%d\n", __func__, ltr559->ps_cal_params[0], ltr559->ps_cal_params[1], ltr559->ps_cal_params[2]);

	if (apply_now) // if apply now, set regs 
		set_ps_range(ltr559->ps_lowthresh ,ltr559->ps_highthresh, LO_N_HI_LIMIT, ltr559);

	mutex_unlock(&ltr559->ps_cal_mutex);

	memset(ltr559->calibrate_buf, 0 , sizeof(ltr559->calibrate_buf));
	snprintf(ltr559->calibrate_buf, sizeof(ltr559->calibrate_buf), "%d,%d,%d", 
		ltr559->ps_cal_params[0], ltr559->ps_cal_params[1], ltr559->ps_cal_params[2]);
	sensors_cdev->params = ltr559->calibrate_buf;

	return 0;
}

static int ltr559_ps_write_calibrate(struct sensors_classdev *sensors_cdev, struct cal_result_t *cal_result)
{
	struct ltr559_data *ltr559 = container_of(sensors_cdev, struct ltr559_data, ps_cdev);
	printk("%s in. bias=%d\n", __func__, cal_result->bias);

	ltr559->ps_factory_ct = cal_result->bias;
	ltr559_ps_power_on_calibration(ltr559, ltr559->ps_factory_ct);
	return 0;
}
static int ltr559_enable_als_sensor(struct i2c_client *client, int val)
{
	int rc;
	struct ltr559_data *data = i2c_get_clientdata(client);
	struct ltr559_platform_data *pdata = data->platform_data;

	printk("%s: val=%d\n", __func__, val);

	if ((val != 0) && (val != 1)) {
		pr_err("%s: invalid value (val = %d)\n", __func__, val);
		return -EINVAL;
	}

	if (val == 1) {
		/* turn on light  sensor */
		if ((data->enable_als_sensor == 0) &&
			(data->enable_ps_sensor == 0)) {
			if (pdata->power_on)
				pdata->power_on(true);
            
			rc = ltr559_init_device(data);
			if (rc) {
				dev_err(&client->dev, "Failed to setup ltr559\n");
				return rc;
			}
		}

		if (data->enable_als_sensor == 0) {
			data->enable_als_sensor = 1;
			rc = als_mode_setup((uint8_t)val, data);
			if (rc) {
				dev_err(&client->dev, "Failed to setup ltr559\n");
				return rc;
			}

			schedule_delayed_work(&data->als_dwork, msecs_to_jiffies(data->als_poll_delay));
		}
	} else {
		data->enable_als_sensor = 0;
		rc = als_mode_setup((uint8_t)val, data);
		if (rc) {
			dev_err(&client->dev, "Failed to setup ltr559\n");
			return rc;
		}
		cancel_delayed_work(&data->als_dwork);
	}

	/* Vote off  regulators if both light and prox sensor are off */
	if ((data->enable_als_sensor == 0) &&
		(data->enable_ps_sensor == 0) &&
		(pdata->power_on)) {
			pdata->power_on(false);
		}

	return 0;
}

static int ltr559_enable_ps_sensor(struct i2c_client *client, int val)
{
	int rc = 0;
	struct ltr559_data *data = i2c_get_clientdata(client);
	struct ltr559_platform_data *pdata = data->platform_data;
	
	printk("%s: val=%d\n", __func__, val);

	if ((val != 0) && (val != 1)) {
		pr_err("%s: invalid value (val = %d)\n", __func__, val);
		return -EINVAL;
	}

	if(val == data->enable_ps_sensor)
	{
		printk("%s PS already %s, just return!\n", __func__, (val==1?"enabled":"disabled"));
		return rc;
	}
	
	if (val == 1) { /* turn on p sensor */
		if (data->enable_als_sensor == 0) 
		{
			if (pdata->power_on)
				pdata->power_on(true);

			rc = ltr559_init_device(data);
			if (rc) {
				dev_err(&client->dev, "Failed to setup ltr559\n");
				return rc;
			}
		}

		ltr559_ps_call_calibration(data);

		rc = ps_mode_setup((uint8_t)val, data);
		if (rc) {
			dev_err(&client->dev, "Failed to setup ltr559\n");
			return rc;
		}
		
		if (data->irq)
			enable_irq(data->irq);

		data->enable_ps_sensor = 1;
	} else {
		if(data->irq)
			disable_irq(data->irq);

		rc = ps_mode_setup((uint8_t)val, data);
		if (rc) {
			dev_err(&client->dev, "Failed to setup ltr559\n");
			return rc;
		}

		if (data->enable_als_sensor == 0) 
		{
			if(pdata->power_on)
				pdata->power_on(false);
		}
		
		data->enable_ps_sensor = 0;
	}
	
	return 0;
}

static int ltr559_als_poll_delay(struct sensors_classdev *sensors_cdev, unsigned int delay_msec)
{
	struct ltr559_data *data = container_of(sensors_cdev, struct ltr559_data, als_cdev);
	data->als_poll_delay = delay_msec;
	return 0;
}

static int ltr559_als_set_enable(struct sensors_classdev *sensors_cdev, unsigned int enable)
{
	struct ltr559_data *data = container_of(sensors_cdev, struct ltr559_data, als_cdev);
	
	if ((enable != 0) && (enable != 1)) {
		pr_err("%s: invalid value(%d)\n", __func__, enable);
		return -EINVAL;
	}

	return ltr559_enable_als_sensor(data->i2c_client, enable);
}

static int ltr559_ps_set_enable(struct sensors_classdev *sensors_cdev, unsigned int enable)
{
	int rc = 0;
	struct ltr559_data *data = container_of(sensors_cdev, struct ltr559_data, ps_cdev);

	if ((enable != 0) && (enable != 1)) {
		pr_err("%s: invalid value(%d)\n", __func__, enable);
		return -EINVAL;
	}

	rc = ltr559_enable_ps_sensor(data->i2c_client, enable);
	return rc;
}

static int ltr559_suspend(struct device *dev)
{
	int ret;
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);

	printk("ltr559 suspend\n");
	if (data->enable_ps_sensor) {
		ret = enable_irq_wake(data->irq);
		if (ret)
			pr_info("%s: disable_irq_wake(%d) failed, err=(%d)\n", __func__, data->irq, ret);
	}

	return 0;
}

static int ltr559_resume(struct device *dev)
{
	int ret;
	struct i2c_client *client = to_i2c_client(dev);
	struct ltr559_data *data = i2c_get_clientdata(client);

	printk("ltr559 resume\n");
	if (data->enable_ps_sensor) {
		ret = disable_irq_wake(data->irq);
		if (ret)
			pr_info("%s: disable_irq_wake(%d) failed, err=(%d)\n", __func__, data->irq, ret);
	}

	return 0;
}


static int ltr559_parse_dt(struct device *dev, struct ltr559_platform_data *ltr_pdata)
{
	struct device_node *np = dev->of_node;
	u32 temp_val;
	int rc;

	/* set functions of platform data */
	ltr_pdata->init = ltr559_platform_hw_init;
	ltr_pdata->exit = ltr559_platform_hw_exit;
	ltr_pdata->power_on = ltr559_platform_hw_power_on;

	rc = of_get_named_gpio_flags(dev->of_node, "liteon,intr", 0, NULL);
	if (rc < 0) {
		dev_err(dev, "Unable to read intr\n");
		return rc;
	}
	ltr_pdata->pfd_gpio_int_no = rc;

	rc = of_property_read_u32(np, "liteon,highthr", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read high threshold\n");
		return rc;
	} else {
		ltr_pdata->pfd_ps_highthresh_def = temp_val;
	}

	rc = of_property_read_u32(np, "liteon,lowthr", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read low threshold\n");
		return rc;
	} else {
		ltr_pdata->pfd_ps_lowthresh_def = temp_val;
	}

	rc = of_property_read_u32(np, "liteon,power_on_cal_max_diff ", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read power_on_cal_max_diff\n");
		return rc;
	} else {
		ltr_pdata->power_on_cal_max_diff = temp_val;
	}

	rc = of_property_read_u32(np, "liteon,call_cal_max_diff", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read call_cal_max_diff\n");
		return rc;
	} else {
		ltr_pdata->call_cal_max_diff = temp_val;
	}

	rc = of_property_read_u32(np, "liteon,power_on_max_ct", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read power_on_max_ct\n");
		return rc;
	} else {
		ltr_pdata->power_on_max_ct = temp_val;
	}

	rc = of_property_read_u32(np, "liteon,ps_3cm_delta", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read ps_3cm_delta\n");
		return rc;
	} else {
		ltr_pdata->ps_3cm_delta = temp_val;
	}

	rc = of_property_read_u32(np, "liteon,ps_5cm_delta", &temp_val);
	if (rc && (rc != -EINVAL)) {
		dev_err(dev, "Unable to read ps_5cm_delta\n");
		return rc;
	} else {
		ltr_pdata->ps_5cm_delta = temp_val;
	}
	
	return 0;
}

/* lijiangshuo add 20161012 for proc system start */
static int ltr559_proc_show(struct seq_file *m, void *v)
{
        return seq_printf(m, "0x%x\n", chip_id);
}

static int ltr559_proc_open(struct inode *inode, struct file *file)
{
        return single_open(file, ltr559_proc_show, NULL);
}

static const struct file_operations ltr559_proc_fops = {
        .open           = ltr559_proc_open,
        .read           = seq_read,
        .llseek         = seq_lseek,
        .release        = single_release,
};

static void create_ltr559_info_proc_file(void)
{
	ltr559_info_proc_file = proc_create("driver/alsprx", 0644, NULL, &ltr559_proc_fops);
	if (!ltr559_info_proc_file) 
	{
		printk(KERN_INFO "ltr559 proc file create failed!\n");
	}
}

static void remove_ltr559_info_proc_file(void)
{
	if(ltr559_info_proc_file){
		remove_proc_entry("driver/alsprx", NULL);
		ltr559_info_proc_file = NULL;
	}
}
/* lijiangshuo add 20161012 for proc system end */

static int ltr559_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	int ret = 0;
	struct ltr559_data *ltr559;
	struct ltr559_platform_data *platdata;

	ltr559 = kzalloc(sizeof(struct ltr559_data), GFP_KERNEL);
	if (!ltr559) {
		dev_err(&ltr559->i2c_client->dev, "%s: Mem Alloc Fail...\n", __func__);
		return -ENOMEM;
	}

	platdata = kzalloc(sizeof(*platdata), GFP_KERNEL);
	if (!platdata) {
		dev_err(&client->dev, "failed to allocate memory for platform data\n");
		return -ENOMEM;
	}
	
	if (client->dev.of_node) {
		memset(platdata, 0 , sizeof(*platdata));
		ret = ltr559_parse_dt(&client->dev, platdata);
		if (ret) {
			dev_err(&client->dev, "Unable to parse platfrom data err=%d\n", ret);
			return ret;
		}
	}

	/* Global pointer for this device */
	sensor_info = ltr559;
	pdev_data = ltr559;

	ltr559->i2c_client = client;
	ltr559->platform_data = platdata;
	ltr559->irq = client->irq;

	/* h/w initialization */
	if (platdata->init)
		ret = platdata->init();

	if (platdata->power_on)
		ret = platdata->power_on(true);

	i2c_set_clientdata(client, ltr559);

	ltr559->gpio_int_no = platdata->pfd_gpio_int_no;
	ltr559->default_ps_lowthresh = platdata->pfd_ps_lowthresh_def;
	ltr559->default_ps_highthresh = platdata->pfd_ps_highthresh_def;
	ltr559->ps_3cm_delta = platdata->ps_3cm_delta;
	ltr559->ps_5cm_delta = platdata->ps_5cm_delta;
	ltr559->power_on_cal_max_diff = platdata->power_on_cal_max_diff;
	ltr559->call_cal_max_diff = platdata->call_cal_max_diff;
	ltr559->power_on_max_ct = platdata->power_on_max_ct;
	ltr559->enable_als_sensor = 0;
	ltr559->enable_ps_sensor = 0;
	ltr559->ps_cal_result = 0;
	ltr559->ps_cal_cross_talk = 0;
	ltr559->ps_lowthresh = ltr559->default_ps_lowthresh;
	ltr559->ps_highthresh = ltr559->default_ps_highthresh;
	mutex_init(&ltr559->ps_cal_mutex);
	
	if (_check_part_id(ltr559) < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Part ID Read Fail...\n", __func__);
		ret = -1;
		goto err_out;
	}

	/* Setup the input subsystem for the ALS */
	ret = als_input_setup(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: ALS Setup Fail...\n", __func__);
		goto err_out;
	}

	/* Setup the input subsystem for the PS */
	ret = ps_input_setup(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: PS Setup Fail...\n", __func__);
		goto err_out;
	}

	/* Create the workqueue for the interrup handler */
	ltr559->workqueue = create_singlethread_workqueue("ltr559_wq");
	if (!ltr559->workqueue) {
		dev_err(&ltr559->i2c_client->dev, "%s: Create WorkQueue Fail...\n", __func__);
		ret = -ENOMEM;
		goto err_out;
	}

	/* Setup and configure both the ALS and PS on the ltr559 device */
	ret = ltr559_init_setup(ltr559);
	if (ret < 0) {
		dev_err(&ltr559->i2c_client->dev, "%s: Setup Fail...\n", __func__);
		goto err_ltr559_setup;
	}

	INIT_DELAYED_WORK(&ltr559->als_dwork, ltr559_als_polling_work_handler); 

	/* Register the sysfs files */
	sysfs_register_device(client);

	/* Register to sensors class */
	ltr559->als_cdev = sensors_light_cdev;
	ltr559->als_cdev.sensors_enable = ltr559_als_set_enable;
	ltr559->als_cdev.sensors_poll_delay = ltr559_als_poll_delay;
	
	memset(&ltr559->als_cdev.cal_result, 0, sizeof(ltr559->als_cdev.cal_result));
	ltr559->ps_cdev = sensors_proximity_cdev;
	ltr559->ps_cdev.sensors_enable = ltr559_ps_set_enable;
	ltr559->ps_cdev.sensors_poll_delay = NULL;
	ltr559->ps_cdev.sensors_calibrate = ltr559_ps_calibrate;
	ltr559->ps_cdev.sensors_write_cal_params = ltr559_ps_write_calibrate;

	memset(&ltr559->ps_cdev.cal_result, 0 , sizeof(ltr559->ps_cdev.cal_result));

	ret = sensors_classdev_register(&ltr559->als_input_dev->dev, &ltr559->als_cdev);
	if (ret) {
		pr_err("%s: Unable to register to sensors class: %d\n", __func__, ret);
		goto err_ltr559_setup;
	}

	ret = sensors_classdev_register(&ltr559->ps_input_dev->dev, &ltr559->ps_cdev);
	if (ret) {
		pr_err("%s: Unable to register to sensors class: %d\n",  __func__, ret);
		goto err_ltr559_class_sysfs;
	}

	if (platdata->power_on)
		ret = platdata->power_on(false);

	dev_dbg(&ltr559->i2c_client->dev, "%s: probe complete\n", __func__);
	return ret;

err_ltr559_class_sysfs:
	sensors_classdev_unregister(&ltr559->als_cdev);
err_ltr559_setup:
	destroy_workqueue(ltr559->workqueue);
err_out:
	if (platdata->power_on)
		platdata->power_on(false);
	if (platdata->exit)
		platdata->exit();
	kfree(ltr559);
	return ret;
}

static const struct i2c_device_id ltr559_id[] = {
	{ DEVICE_NAME, 0 },
	{}
};

static struct of_device_id liteon_match_table[] = {
		{ .compatible = "liteon,ltr559",},
		{ },
};

static const struct dev_pm_ops ltr559_pm_ops = {
	.suspend	= ltr559_suspend,
	.resume	= ltr559_resume,
};

static struct i2c_driver ltr559_driver = {
	.probe = ltr559_probe,
	.id_table = ltr559_id,
	.driver = {
		.owner = THIS_MODULE,
		.name = DEVICE_NAME,
		.of_match_table = liteon_match_table,
		.pm = &ltr559_pm_ops,
	},
};

static int __init ltr559_init(void)
{
	int ret = 0;

	if((ret = i2c_add_driver(&ltr559_driver)) < 0)
		printk(KERN_ERR "ltr559 i2c_add_driver() failed!\n");

/* lijiangshuo add 20161012 for proc system start */
	if(0xff != chip_id)
		create_ltr559_info_proc_file();
/* lijiangshuo add 20161012 for proc system end */

	return ret;
}

static void __exit ltr559_exit(void)
{
	i2c_del_driver(&ltr559_driver);

/* lijiangshuo add 20161012 for proc system start */
	if(0xff != chip_id)
		remove_ltr559_info_proc_file();
/* lijiangshuo add 20161012 for proc system end */
}

module_init(ltr559_init)
module_exit(ltr559_exit)

MODULE_AUTHOR("Lite-On Technology Corp");
MODULE_DESCRIPTION("LTR-559ALSPS Driver");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_VERSION(DRIVER_VERSION);
