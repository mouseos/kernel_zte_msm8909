/* Copyright (C) 2012-2014
 * Written by Andy Mi <andy-mi@rohm.com.cn>
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 */
/*
 *  This is Linux kernel modules for ambient light + proximity sensor
 *  Revision History
 *  2012-7-19:    Ver. 1.0    New release together with a porting guide.
 *  2012-8-14:    Ver. 1.1    Added calibration and set thresholds methods.
 *        Besides,thresholds are automatically changed
 *        if a ps int is triggered to avoid constant interrupts.
 *  2014-1-09:    Ver. 1.2    Modified some functions for rpr521
 *  2016-8-18:    Ver. 1.3    Fix suspend/resume bug
 *  2016-9-22:    Ver. 1.4    Optimize als algorithm  
 */
#include <linux/debugfs.h>
#include <linux/wakelock.h>
#include <linux/regulator/consumer.h>
#include <linux/workqueue.h>
#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/irq.h>
#include <linux/input.h>
#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/string.h>
#include <linux/miscdevice.h>
#include <linux/uaccess.h>
#include <linux/unistd.h>
#include <linux/platform_device.h>
#include <linux/pm.h>
#include <linux/of_gpio.h>
#include <linux/sensors.h>
#include <linux/of_gpio.h>
#include	<linux/proc_fs.h> // lijiangshuo add for proc system
#include "rpr0521c_driver.h"

/*************** Global Data ******************/
#define ROHM_PSALS_ALSMAX		65535
#define ROHM_PSALS_PSMAX		4095

#define JUDGE_FIXED_COEF		1000
#define MAX_OUTRANGE			65535
#define MAXRANGE_NMODE		0xFFFF 
#define MAXSET_CASE			4
#define MLUX_UNIT				1000

/* parameter for als calculation */
#define COEFFICIENT               (4)
unsigned long data0_coefficient[COEFFICIENT] = {0};
unsigned long data1_coefficient[COEFFICIENT] = {0};
unsigned long judge_coefficient[COEFFICIENT] = {0};

#define _AUTO_THRESHOLD_CHANGE_

/* mode control table */
#define MODE_CTL_FACTOR (16)
static const struct MCTL_TABLE {
	short ALS;
	short PS;
} mode_table[MODE_CTL_FACTOR] = {
	{  0,   0},   /*  0 */
	{  0,  10},   /*  1 */
	{  0,  40},   /*  2 */
	{  0, 100},   /*  3 */
	{  0, 400},   /*  4 */
	{100,  50},   /*  5 */
	{100, 100},   /*  6 */
	{100, 400},   /*  7 */
	{400,   0},   /*  8 */
	{400, 100},   /*  9 */
	{400,   0},   /* 10 */
	{400, 400},   /* 11 */
	{  50,  50},   /* 12 */
	{  0,   0},   /* 13 */
	{  0,   0},   /* 14 */
	{  0,   0}    /* 15 */
};

/* gain table */
#define GAIN_FACTOR (16)
static const struct GAIN_TABLE {
	unsigned char DATA0; /* grace modify in 2014.5.7 */
	unsigned char DATA1; /* grace modify in 2014.5.7 */
} gain_table[GAIN_FACTOR] = {
	{  1,   1},   /*  0 */
	{  0,   0},   /*  1 */
	{  0,   0},   /*  2 */
	{  0,   0},   /*  3 */
	{  2,   1},   /*  4 */
	{  2,   2},   /*  5 */
	{  0,   0},   /*  6 */
	{  0,   0},   /*  7 */
	{  0,   0},   /*  8 */
	{  0,   0},   /*  9 */
	{ 64,  64},   /* 10 */
	{  0,   0},   /* 11 */
	{  0,   0},   /* 12 */
	{  0,   0},   /* 13 */
	{128,  64},   /* 14 */
	{128, 128}    /* 15 */
};


/* static struct tmd2772_chip *pdev_data;*/
static struct sensors_classdev sensors_light_cdev = {
	.name = "lightsensor",
	.vendor = "rohm",
	.version = 1,
	.handle = SENSORS_LIGHT_HANDLE,
	.type = SENSOR_TYPE_LIGHT,
	.max_range = "43000",
	.resolution = "0.0125",
	.sensor_power = "0.20",
	.min_delay = 1000, /* in microseconds */
	.fifo_reserved_event_count = 0,
	.fifo_max_event_count = 0,
	.enabled = 0,
	.delay_msec = 100,
	.sensors_enable = NULL,
	.sensors_poll_delay = NULL,
};

static struct sensors_classdev sensors_proximity_cdev = {
	.name = "proximitysensor",
	.vendor = "rohm",
	.version = 1,
	.handle = SENSORS_PROXIMITY_HANDLE,
	.type = SENSOR_TYPE_PROXIMITY,
	.max_range = "5",
	.resolution = "5.0",
	.sensor_power = "3",
	.min_delay = 1000, /* in microseconds */
	.fifo_reserved_event_count = 0,
	.fifo_max_event_count = 0,
	.enabled = 0,
	.delay_msec = 100,
	.sensors_enable = NULL,
	.sensors_poll_delay = NULL,
	.flags = 3,
};

/* lijiangshuo add for proc system start */
static int chip_id = 0xff;
static struct proc_dir_entry *rpr521_info_proc_file;
/* lijiangshuo add for proc system end */

/*************** Functions ******************/

/**
 * @Brief: rpr0521_register_dump print register value for debug
 * @Param: reg_address regsiter address
 * @return: return register's value
 */
static int rpr0521_register_dump(struct ALS_PS_DATA *data, int addr)
{
	int  read_data = 0;

	if (!data || !data->client){
		printk(" Parameter error \n");
		return -EINVAL;;
	}

	if( addr >  REG_ALSDATA0TL_MBS || addr < REG_SYSTEMCONTROL){
		printk( "reg =0x%x  is out of range!!!", addr);
		return -EINVAL;
	}

	/*read */
	read_data = i2c_smbus_read_byte_data(data->client, addr);
	if (read_data < 0) {
		printk( "ps_rpr0521_driver_general_read : transfer error \n");
		return -EINVAL;
	}

	printk( "reg(0x%x) = 0x%x \n", addr, read_data);
	return read_data;
}

static int rpr_power_on(struct ALS_PS_DATA *data, bool on)
{
	int rc;

	if (!on)
		goto power_off;

	rc = regulator_enable(data->vdd);
	if (rc) {
		dev_err(&data->client->dev, "Regulator vdd enable failed rc=%d\n", rc);
		return rc;
	}

	rc = regulator_enable(data->vio);
	if (rc) {
		dev_err(&data->client->dev, "Regulator vio enable failed rc=%d\n", rc);
		regulator_disable(data->vdd);
	}

	return rc;

power_off:
	rc = regulator_disable(data->vdd);
	if (rc) {
		dev_err(&data->client->dev, "Regulator vdd disable failed rc=%d\n", rc);
		return rc;
	}
	rc = regulator_disable(data->vio);
	if (rc)
		dev_err(&data->client->dev, "Regulator vio disable failed rc=%d\n", rc);
	return rc;
}

static int rpr_power_init(struct ALS_PS_DATA *data, bool on)
{
	int rc;

	if (!on)
		goto pwr_deinit;

	data->vdd = regulator_get(&data->client->dev, "vdd");
	if (IS_ERR(data->vdd)) {
		rc = PTR_ERR(data->vdd);
		dev_err(&data->client->dev, "Regulator get failed vdd rc=%d\n", rc);
		return rc;
	}

	if (regulator_count_voltages(data->vdd) > 0) {
		rc = regulator_set_voltage(data->vdd, RPR0521C_VDD_MIN_UV, RPR0521C_VDD_MAX_UV);
		if (rc) {
			dev_err(&data->client->dev, "Regulator set_vtg failed vdd rc=%d\n", rc);
			goto reg_vdd_put;
		}
	}

	data->vio = regulator_get(&data->client->dev, "vio");
	if (IS_ERR(data->vio)) {
		rc = PTR_ERR(data->vio);
		dev_err(&data->client->dev, "Regulator get failed vio rc=%d\n", rc);
		goto reg_vdd_set_vtg;
	}

	if (regulator_count_voltages(data->vio) > 0) {
		rc = regulator_set_voltage(data->vio, RPR0521C_VIO_MIN_UV, RPR0521C_VIO_MAX_UV);
		if (rc) {
			dev_err(&data->client->dev, "Regulator set_vtg failed vio rc=%d\n", rc);
			goto reg_vio_put;
		}
	}

	return 0;

reg_vio_put:
	regulator_put(data->vio);
reg_vdd_set_vtg:
	if (regulator_count_voltages(data->vdd) > 0)
		regulator_set_voltage(data->vdd, 0, RPR0521C_VDD_MAX_UV);
reg_vdd_put:
	regulator_put(data->vdd);
	return rc;
pwr_deinit:
	if (regulator_count_voltages(data->vdd) > 0)
		regulator_set_voltage(data->vdd, 0, RPR0521C_VDD_MAX_UV);
	regulator_put(data->vdd);
	if (regulator_count_voltages(data->vio) > 0)
		regulator_set_voltage(data->vio, 0, RPR0521C_VIO_MAX_UV);
	regulator_put(data->vio);
	return 0;
}

/*************** Initialze Functions ******************/
static int rpr521_init_client(struct i2c_client *client)
{
	struct init_func_write_data {
		unsigned char mode_ctl;
		unsigned char psals_ctl;
		unsigned char persist;
		unsigned char reserved0;
		unsigned char reserved1;
		unsigned char reserved2;
		unsigned char reserved3;
		unsigned char reserved4;
		unsigned char reserved5;
		unsigned char intr;
		unsigned char psth_hl;
		unsigned char psth_hh;
		unsigned char psth_ll;
		unsigned char psth_lh;
		unsigned char alsth_hl;
		unsigned char alsth_hh;
		unsigned char alsth_ll;
		unsigned char alsth_lh;
	} write_data;

	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int result;
	unsigned char gain;

	unsigned char mode_ctl = PS_ALS_SET_MODE_CONTROL;
	unsigned char psals_ctl = PS_ALS_SET_ALSPS_CONTROL;
	unsigned char persist = PS_ALS_SET_INTR_PERSIST;
	unsigned char intr = PS_ALS_SET_INTR;
	unsigned short psth_upper = als_ps->ps_th_h;
	unsigned short psth_low = als_ps->ps_th_l;
	unsigned short alsth_upper = PS_ALS_SET_ALS_TH;
	unsigned short alsth_low = PS_ALS_SET_ALS_TL;

	/* execute software reset */
	result =  i2c_smbus_write_byte_data(client, REG_SYSTEMCONTROL, 0xC0);
	if (result != 0)
		return result;

	write_data.mode_ctl  = mode_ctl;
	write_data.psals_ctl = psals_ctl;
	write_data.persist   = persist;
	write_data.reserved0 = 0;
	write_data.reserved1 = 0;
	write_data.reserved2 = 0;
	write_data.reserved3 = 0;
	write_data.reserved4 = 0;
	write_data.reserved5 = 0;
	write_data.intr = intr;
	write_data.psth_hl = CONVERT_TO_BE(psth_upper) & MASK_CHAR;
	write_data.psth_hh = CONVERT_TO_BE(psth_upper) >> 8;
	write_data.psth_ll = CONVERT_TO_BE(psth_low) & MASK_CHAR;
	write_data.psth_lh = CONVERT_TO_BE(psth_low) >> 8;
	write_data.alsth_hl = CONVERT_TO_BE(alsth_upper) & MASK_CHAR;
	write_data.alsth_hh = CONVERT_TO_BE(alsth_upper) >> 8;
	write_data.alsth_ll = CONVERT_TO_BE(alsth_low) & MASK_CHAR;
	write_data.alsth_lh = CONVERT_TO_BE(alsth_low) >> 8;
	result = i2c_smbus_write_i2c_block_data(client, REG_MODECONTROL, sizeof(write_data), (unsigned char *)&write_data);

	if (result < 0) {
		pr_debug("%s: i2c write fail.\n", __func__);
		return result;
	}

	gain = (psals_ctl & 0x3C) >> 2;

	als_ps->enable = mode_ctl;
	als_ps->als_time = mode_table[(mode_ctl & 0xF)].ALS;
	als_ps->ps_time = mode_table[(mode_ctl & 0xF)].PS;
	als_ps->persistence = persist;
	als_ps->als_th_l = alsth_low;
	als_ps->als_th_h = alsth_upper;
	als_ps->control = psals_ctl;
	als_ps->gain0 = gain_table[gain].DATA0;
	als_ps->gain1 = gain_table[gain].DATA1;
	als_ps->ledcurrent = psals_ctl & 0x03;

	als_ps->enable_als_sensor = 0;
	als_ps->enable_ps_sensor = 0;
	als_ps->als_suspend_flag = 0;
	als_ps->ps_suspend_flag  = 0;

	als_ps->ps_th_h_back = als_ps->ps_th_h;
	als_ps->ps_th_l_back = als_ps->ps_th_l;

	return result;
}

static int rpr521_init_device(struct i2c_client *client)
{
	struct init_func_write_data {
		unsigned char mode_ctl;
		unsigned char psals_ctl;
		unsigned char persist;
		unsigned char reserved0;
		unsigned char reserved1;
		unsigned char reserved2;
		unsigned char reserved3;
		unsigned char reserved4;
		unsigned char reserved5;
		unsigned char intr;
		unsigned char psth_hl;
		unsigned char psth_hh;
		unsigned char psth_ll;
		unsigned char psth_lh;
		unsigned char alsth_hl;
		unsigned char alsth_hh;
		unsigned char alsth_ll;
		unsigned char alsth_lh;
	} write_data;

	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int result;
	unsigned char mode_ctl = PS_ALS_SET_MODE_CONTROL;
	unsigned char psals_ctl = PS_ALS_SET_ALSPS_CONTROL;
	unsigned char persist = PS_ALS_SET_INTR_PERSIST;
	unsigned char intr = PS_ALS_SET_INTR;
	unsigned short psth_upper = als_ps->ps_th_h;
	unsigned short psth_low = als_ps->ps_th_l;
	unsigned short alsth_upper = PS_ALS_SET_ALS_TH;
	unsigned short alsth_low = PS_ALS_SET_ALS_TL;

	/* execute software reset */
	result =  i2c_smbus_write_byte_data(client, REG_SYSTEMCONTROL, 0xC0);
	if (result != 0)
		return result;

	write_data.mode_ctl = mode_ctl;
	write_data.psals_ctl = psals_ctl;
	write_data.persist = persist;
	write_data.reserved0 = 0;
	write_data.reserved1 = 0;
	write_data.reserved2 = 0;
	write_data.reserved3 = 0;
	write_data.reserved4 = 0;
	write_data.reserved5 = 0;
	write_data.intr = intr;
	write_data.psth_hl = CONVERT_TO_BE(psth_upper) & MASK_CHAR;
	write_data.psth_hh = CONVERT_TO_BE(psth_upper) >> 8;
	write_data.psth_ll = CONVERT_TO_BE(psth_low) & MASK_CHAR;
	write_data.psth_lh = CONVERT_TO_BE(psth_low) >> 8;
	write_data.alsth_hl = CONVERT_TO_BE(alsth_upper) & MASK_CHAR;
	write_data.alsth_hh = CONVERT_TO_BE(alsth_upper) >> 8;
	write_data.alsth_ll = CONVERT_TO_BE(alsth_low) & MASK_CHAR;
	write_data.alsth_lh = CONVERT_TO_BE(alsth_low) >> 8;
	result = i2c_smbus_write_i2c_block_data(client, REG_MODECONTROL, sizeof(write_data), (unsigned char *)&write_data);

	if (result < 0) {
		pr_debug("%s: i2c write fail.\n", __func__);
		return result;
	}

	return result;
}

/******************************************************************************
 * NAME     : rpr521_set_enable
 * FUNCTION : set measurement time according to enable
 * REMARKS  : this function will overwrite the work mode.
 *                if it is called improperly,
 *                you may shutdown some part unexpectedly.
 *                please check als_ps->enable first.
 *                I assume it is run in normal mode.
 *                If you want low noise mode,
 *                the code should be modified.
 *****************************************************************************/
static int rpr521_set_enable(struct i2c_client *client, int enable)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	if (enable > 0xFb) {
		pr_debug("%s: invalid measurement time setting.\n", __func__);
		return -EINVAL;
	} else {
		int ret;

		mutex_lock(&als_ps->update_lock);
		ret = i2c_smbus_write_byte_data(client, REG_MODECONTROL, enable);
		mutex_unlock(&als_ps->update_lock);

		als_ps->enable = enable;
		als_ps->als_time = mode_table[(enable & 0xF)].ALS;
		als_ps->ps_time = mode_table[(enable & 0xF)].PS;
		mdelay(100);
		return ret;
	}
}

static int rpr521_set_ps_threshold_low(struct i2c_client *client, int threshold)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int ret;
	unsigned short write_data;

	/* check whether the parameter is valid */
	if (threshold > REG_PSTL_MAX) {
		pr_debug("%s: exceed maximum possible value.\n", __func__);
		return -EINVAL;
	}

	/* write register to rpr521 via i2c */
	write_data = CONVERT_TO_BE(threshold);
	mutex_lock(&als_ps->update_lock);
	ret = i2c_smbus_write_i2c_block_data(client, REG_PSTL,
	sizeof(write_data), (unsigned char *)&write_data);
	mutex_unlock(&als_ps->update_lock);
	if (ret < 0) {
		pr_debug("%s: write i2c fail.\n", __func__);
		return ret;
	}
	als_ps->ps_th_l = threshold;

	return 0;
}

static int rpr521_set_ps_threshold_high(struct i2c_client *client, int threshold)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int ret;
	unsigned short write_data;

	/* check whether the parameter is valid */
	if (threshold > REG_PSTH_MAX) {
		pr_debug("%s: exceed maximum possible value.\n", __func__);
		return -EINVAL;
	}

	/* write register to rpr521 via i2c */
	write_data = CONVERT_TO_BE(threshold);
	mutex_lock(&als_ps->update_lock);
	ret = i2c_smbus_write_i2c_block_data(client, REG_PSTH,
	sizeof(write_data), (unsigned char *)&write_data);
	mutex_unlock(&als_ps->update_lock);
	if (ret < 0) {
		pr_debug("%s: write i2c fail.\n", __func__);
		return ret;
	}
	als_ps->ps_th_h = threshold;

	return 0;
}

/* Note: only get the calibration crosstalk, without setting registers */
static unsigned int rpr521_ps_get_calibration_crosstalk(struct ALS_PS_DATA *als_ps)
{
	int average = 0, i = 0;
	s32 ps_raw_data, reg_modecontrl;
	char interrupt_old_setting, tmp;
	
	interrupt_old_setting = i2c_smbus_read_byte_data(als_ps->client, REG_INTERRUPT);
	tmp = interrupt_old_setting & 0XFE;
	i2c_smbus_write_byte_data(als_ps->client, REG_INTERRUPT, tmp);

	reg_modecontrl = i2c_smbus_read_byte_data(als_ps->client, REG_MODECONTROL);

	rpr521_set_enable(als_ps->client, PS_EN|PS_ONE_PULSE|PS10MS);

	while (i < 5) {
		msleep(20);
		ps_raw_data = i2c_smbus_read_word_data(als_ps->client, REG_PSDATA);
		if (ps_raw_data < 0)
			pr_debug("%s: i2c read ps data fail.\n", __func__);
		else
		{
			i++;
			printk("%s ps_raw_data[%d]=%d\n", __func__, i, ps_raw_data);
			average += ps_raw_data & 0xFFF;
		}
	}

	average /= 5;
	als_ps->ps_cal_cross_talk = average;
	rpr521_set_enable(als_ps->client, reg_modecontrl);
	i2c_smbus_write_byte_data(als_ps->client, REG_INTERRUPT, interrupt_old_setting);

	printk("%s average=%d\n", __func__, average);

	return average;
}

/* check the ps_cal_crosstalk is proper 
 * ps_avg: the ps_cal_crosstalk to be checked
 * value: number to be compared. not used in factory_cal, set to the factory_cal_ct when start-up calibration
 * type: cal type: factory or start-up or call
*/
static void rpr521_ps_set_calibration_result(struct ALS_PS_DATA *als_ps, u16 ps_avg, u16 value, int type)
{	
	uint16_t ps_highthresh, ps_lowthresh;
	int current_ct = als_ps->ps_th_h_back - als_ps->ps_3cm_delta;
		
	als_ps->ps_cal_result = 1;
	ps_highthresh= ps_avg + als_ps->ps_3cm_delta;
	ps_lowthresh = ps_avg + als_ps->ps_5cm_delta;
	
	switch(type)
	{
	case PS_CAL_FACTORY: // factory cal absolutely no shelter, need to decide wether is out of range
		if((ps_avg >= REG_PSTL_MAX) || (ps_highthresh >= REG_PSTL_MAX))
		{
			printk("%s too big ps_cal_crosstalk %d. No factory calibration done!\n", __func__, ps_avg);
			als_ps->ps_cal_result = 2;
		}
		break;
	case PS_CAL_STARTUP: // startup cal, compare ps_avg with ps_factory_cal_value
		if((value > 0)&&(ps_avg > value)&&((ps_avg - value) > 300)) 
		{
			als_ps->ps_cal_result = 0;
			als_ps->ps_th_h_back = value + als_ps->ps_3cm_delta;
			als_ps->ps_th_l_back = value + als_ps->ps_5cm_delta;
			printk("%s ps_cal_startup failed! ps_avg %d exceed %d too much\n", __func__, ps_avg, value);
		}
		if((value == 0)&&(ps_avg > als_ps->power_on_max_ct))
		{
			als_ps->ps_cal_result = 0;
			printk("%s ps_cal_startup failed! ps_avg %d exceed power_on_max_ct %d\n", __func__, ps_avg, als_ps->power_on_max_ct);
		}
		break;
	case PS_CAL_CALL: // call cal, compare ps_avg with current-used value. not used on Qualcom platform
		if((ps_avg > current_ct)&&((ps_avg - current_ct) > 400))
		{
			als_ps->ps_cal_result = 0;
			printk("%s ps_avg %d exceed the start up cal value %d too much(%d)!\n",
				__func__, ps_avg, current_ct, (ps_avg - current_ct));
		}
		break;
	default:
		printk("%s with wrong type %d\n!", __func__, type);
		als_ps->ps_cal_result = 0;
		break;
	}

	if(als_ps->ps_cal_result == 1)
	{
		als_ps->ps_th_h_back = ps_highthresh;
		als_ps->ps_th_l_back = ps_lowthresh;
	}
	printk("%s out. cal_result=%d ht=%d lt=%d\n", __func__, 
		als_ps->ps_cal_result, als_ps->ps_th_h_back, als_ps->ps_th_l_back);
}

static void rpr521_ps_call_calibration(struct ALS_PS_DATA *als_ps)
{
	rpr521_ps_get_calibration_crosstalk(als_ps);
	rpr521_ps_set_calibration_result(als_ps, als_ps->ps_cal_cross_talk, 0, PS_CAL_CALL);

	rpr521_set_ps_threshold_high(als_ps->client, als_ps->ps_th_h_back);
	rpr521_set_ps_threshold_low(als_ps->client, als_ps->ps_th_l_back);
	
	printk("%s ct=%d lowthresh=%d highthres=%d cal_result=%d\n", __func__, 
		als_ps->ps_cal_cross_talk, als_ps->ps_th_l_back, als_ps->ps_th_h_back, als_ps->ps_cal_result);
}

static void rpr521_ps_power_on_calibration(struct ALS_PS_DATA *als_ps, int value)
{
	rpr521_ps_get_calibration_crosstalk(als_ps);
	rpr521_ps_set_calibration_result(als_ps, als_ps->ps_cal_cross_talk, value, PS_CAL_STARTUP);

	rpr521_set_ps_threshold_high(als_ps->client, als_ps->ps_th_h_back);
	rpr521_set_ps_threshold_low(als_ps->client, als_ps->ps_th_l_back);

	printk("%s out. ps_h=%d ps_l=%d factory_param=%d\n", __func__, als_ps->ps_th_h_back, als_ps->ps_th_l_back, value);
}

/* factory ps calibration, make sure no any shelter above the p-sensor window */
static int rpr521_ps_calibrate(struct sensors_classdev *sensors_cdev, int axis, int apply_now)
{
	struct ALS_PS_DATA *als_ps = container_of(sensors_cdev, struct ALS_PS_DATA, ps_cdev);

	rpr521_ps_get_calibration_crosstalk(als_ps);
	rpr521_ps_set_calibration_result(als_ps, als_ps->ps_cal_cross_talk, 0, PS_CAL_FACTORY);

	if(als_ps->ps_cal_result == 1)
	{
		als_ps->ps_cal_params[0] = als_ps->ps_th_h_back;
		als_ps->ps_cal_params[1] = als_ps->ps_th_l_back;
		als_ps->ps_cal_params[2] = als_ps->ps_cal_cross_talk;
	}
	printk("%s result is %d,%d,%d\n", __func__, als_ps->ps_cal_params[0], als_ps->ps_cal_params[1], als_ps->ps_cal_params[2]);

	if (apply_now) // if apply now, set regs 
	{
		rpr521_set_ps_threshold_high(als_ps->client, als_ps->ps_th_h_back);
		rpr521_set_ps_threshold_low(als_ps->client, als_ps->ps_th_l_back);
	}

	memset(als_ps->calibrate_buf, 0 , sizeof(als_ps->calibrate_buf));
	snprintf(als_ps->calibrate_buf, sizeof(als_ps->calibrate_buf), "%d,%d,%d", 
		als_ps->ps_cal_params[0], als_ps->ps_cal_params[1], als_ps->ps_cal_params[2]);
	sensors_cdev->params = als_ps->calibrate_buf;

	return 0;
}

static int rpr521_ps_write_calibrate(struct sensors_classdev *sensors_cdev, struct cal_result_t *cal_result)
{
	struct ALS_PS_DATA *als_ps = container_of(sensors_cdev, struct ALS_PS_DATA, ps_cdev);
	printk("%s in. bias=%d\n", __func__, cal_result->bias);

	als_ps->ps_factory_ct = cal_result->bias;
	rpr521_ps_power_on_calibration(als_ps, als_ps->ps_factory_ct);
	return 0;
}

static int rpr521_enable_ps_sensor(struct i2c_client *client, int val)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int tmp, rc;

	printk("rpr521 enable PS sensor -> %d\n", val);

	if ((val != 0) && (val != 1)) {
		pr_debug("%s:store unvalid value=%d\n", __func__, val);
		return -EINVAL;
	}

	if (val == 1) {
		if(als_ps->enable_ps_sensor == 0 && als_ps->enable_als_sensor == 0) {
			rc = rpr_power_on(als_ps, true);
			if(rc) {
				dev_err(&client->dev, "power on failed");
				return rc;  
			}

			rc = rpr521_init_device(client);
			if(rc) {
				dev_err(&client->dev, "device init failed");
				return rc;
			}
		}
			
		if (als_ps->enable_ps_sensor == 0) {
			als_ps->enable_ps_sensor = 1;
			//rpr521_set_ps_threshold_high(client, als_ps->ps_th_h_back);
			//rpr521_set_ps_threshold_low(client, als_ps->ps_th_l_back);
			rpr521_ps_call_calibration(als_ps);

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			pr_debug("%s: tmp=%x\n", __func__, tmp);
			tmp = tmp | 0x40;
			rpr521_set_enable(client, tmp);
		}
	} else{
		if (als_ps->enable_ps_sensor == 1) {
			als_ps->enable_ps_sensor = 0;

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			tmp = tmp & (~0x40);
			rpr521_set_enable(client, tmp);
		}
	}

	if(als_ps->enable_ps_sensor == 0 && als_ps->enable_als_sensor == 0) {
		rc = rpr_power_on(als_ps, false);
		if (rc) {
			dev_err(&client->dev, "power on failed");
			return rc;  			
		}
	}
        
	return 0;
}

#if _FUNCTION_USED_
static int rpr521_set_persist(struct i2c_client *client, int persist)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int ret;

	/* check whether the parameter is valid */
	if (persist > PERSISTENCE_MAX) {
		pr_debug("%s: exceed maximum possible value.\n", __func__);
		return -EINVAL;
	}

	/* write register to rpr521 via i2c */
	mutex_lock(&als_ps->update_lock);
	ret = i2c_smbus_write_byte_data(client, REG_PERSISTENCE, persist);
	mutex_unlock(&als_ps->update_lock);
	if (ret < 0) {
		pr_debug("%s: write i2c fail.\n", __func__);
		return ret;
	}
	als_ps->persistence = persist;

	return 0;
}

static int rpr521_set_control(struct i2c_client *client, int control)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	int ret;
	unsigned char gain, led_current;

	if (control > REG_ALSPSCTL_MAX) {
		pr_debug("%s: exceed maximum possible value.\n", __func__);
		return -EINVAL;
	}

	gain = (control & 0x3C) >> 2;
	led_current = control & 0x03;

	if (!((gain == ALSGAIN_X1X1) || (gain == ALSGAIN_X1X2) ||
			(gain == ALSGAIN_X2X2) || (gain == ALSGAIN_X64X64)
			|| (gain == ALSGAIN_X128X64) || (gain == ALSGAIN_X128X128))) {
		pr_debug("%s: invalid gain setting.\n", __func__);
		return -EINVAL;
	}

	mutex_lock(&als_ps->update_lock);
	ret = i2c_smbus_write_byte_data(client, REG_ALSPSCONTROL, control);
	mutex_unlock(&als_ps->update_lock);
	if (ret < 0) {
		pr_debug("%s: write i2c fail.\n", __func__);
		return ret;
	}
	als_ps->control = control;
	als_ps->gain0 = gain_table[gain].DATA0;
	als_ps->gain1 = gain_table[gain].DATA1;
	als_ps->ledcurrent = led_current;

	return ret;
}
#endif

/******************************************************************************
 * NAME       : calc_rohm_als_data
 * FUNCTION   : calculate illuminance data for rpr521
 * REMARKS    : final_data is 1000 times, which is defined
 *                as CUT_UNIT, of the actual lux value
 *****************************************************************************/
static int calc_rohm_als_data(unsigned short data0, unsigned short data1, unsigned char gain0, unsigned char gain1, unsigned short  time)
{
	unsigned int	final_data;
	calc_data_type	calc_data;
	calc_ans_type	calc_ans;
	unsigned long	max_range;

	/* set the value of measured als data */
	calc_data.als_data0  = data0;
	calc_data.als_data1  = data1;
	calc_data.gain_data0 = gain0; 

	max_range = (unsigned long)MAX_OUTRANGE;

	/* calculate data */
	if (calc_data.als_data0 == MAXRANGE_NMODE)
	{
		calc_ans.positive = max_range;
	}else{
		unsigned long	calc_judge;
		unsigned char	set_case;

		/* get the value which is measured from power table */
		calc_data.als_time = time ;
		if (calc_data.als_time == 0)
		{
			/* issue error value when time is 0 */
			pr_err("calc_data.als_time  == 0\n"); //grace modify in 2014.4.9
			return (CALC_ERROR);
		}

		calc_judge = calc_data.als_data1 * JUDGE_FIXED_COEF;
		if (calc_judge < (calc_data.als_data0 * judge_coefficient[0]))
			set_case = 0;
		else if (calc_judge < (calc_data.als_data0 * judge_coefficient[1]))
			set_case = 1;
		else if (calc_judge < (calc_data.als_data0 * judge_coefficient[2]))
			set_case = 2;
		else if (calc_judge < (calc_data.als_data0 * judge_coefficient[3]))
			set_case = 3;
		else
			set_case = MAXSET_CASE;

		if (set_case >= MAXSET_CASE)
			calc_ans.positive = 0; //which means that lux output is 0
		else
		{
			calc_data.gain_data1 = gain1;
			calc_data.data0 = (unsigned long long )(data0_coefficient[set_case] * calc_data.als_data0) * calc_data.gain_data1;
			calc_data.data1 = (unsigned long long )(data1_coefficient[set_case] * calc_data.als_data1) * calc_data.gain_data0;
			if(calc_data.data0 < calc_data.data1)  //In this case, data will be less than 0. As data is unsigned long long, it will become extremely big.
				return (CALC_ERROR);

			calc_data.data = calc_data.data0 - calc_data.data1;
			calc_data.dev_unit = calc_data.gain_data0 * calc_data.gain_data1 * calc_data.als_time * 10;    //24 bit at max (128 * 128 * 100 * 10)
			if (calc_data.dev_unit == 0)
				/* issue error value when dev_unit is 0 */
				return (CALC_ERROR);

			/* calculate a positive number */
			//calc_ans.positive = (unsigned long)((unsigned long)(calc_data.data) / calc_data.dev_unit);
			calc_ans.positive = (unsigned long)div_s64(calc_data.data, calc_data.dev_unit);
			if (calc_ans.positive > max_range)
				calc_ans.positive = max_range;
		}
	}

	final_data = calc_ans.positive * MLUX_UNIT; 
	return final_data;
}


/******************************************************************************
 * NAME       : calculate_ps_data
 * FUNCTION   : calculate proximity data for rpr521
 * REMARKS    : 12 bit output
 *****************************************************************************/
static int calc_rohm_ps_data(unsigned short ps_reg_data)
{
	return ps_reg_data & 0xFFF;
}

static unsigned int rpr521_als_data_to_level(unsigned int als_data)
{
	return als_data;
}

static void rpr521_reschedule_work(struct ALS_PS_DATA *als_ps, unsigned long delay)
{
	unsigned long flags;

	spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);

	/*
	 * If work is already scheduled then
	 * subsequent schedules will not
	 * change the scheduled time that's
	 * why we have to cancel it first.
	 */
	cancel_delayed_work(&als_ps->dwork);
	schedule_delayed_work(&als_ps->dwork, delay);

	spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
}

static int rpr521_set_als_poll_delay(struct i2c_client *client, unsigned int val)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	if (val < PS_ALS_SET_MIN_DELAY_TIME * 1000)
		val = PS_ALS_SET_MIN_DELAY_TIME * 1000;

	als_ps->als_poll_delay = val / 1000;    /* convert us => ms */

	if (als_ps->enable_als_sensor == 1) {
		unsigned long flags;
		spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);
		cancel_delayed_work(&als_ps->als_dwork);
		schedule_delayed_work(&als_ps->als_dwork, msecs_to_jiffies(als_ps->als_poll_delay));
		spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
	}

	return 0;
}

/*===========================================================================
  FUNCTION      rpr521_change_gain_dynamic
  DESCRIPTION   change gain to 64x when mlux < ALS_AUTO_LUX_LOW(900*1000)
                change gain to 2x  when mlux >= ALS_AUTO_LUX_HIGH(1000*1000)
  RETURN VALUE  
  SIDE EFFECT   None
  ===========================================================================*/
int rpr521_change_gain_dynamic(struct ALS_PS_DATA *als_ps)
{
	int result;
	char tmp, enable_data;
	int changed = 0;

	//if current lux >= ALS_AUTO_LUX_HIGH (last_lux < ALS_AUTO_LUX_HIGH), change gain to 2x
	if(als_ps->als_data >= ALS_AUTO_LUX_HIGH && als_ps->last_als_data < ALS_AUTO_LUX_HIGH)
	{
		//disable als
		enable_data = i2c_smbus_read_byte_data(als_ps->client, REG_MODECONTROL);
		if (enable_data < 0)  
			printk( "I2C read error!!!\n");

		enable_data = enable_data & 0x7f;
       
		result =  i2c_smbus_write_byte_data(als_ps->client, REG_MODECONTROL, enable_data);
		if (result < 0)  
			printk( "I2C write error!!!\n");

		//read als current gain data
		tmp = i2c_smbus_read_byte_data(als_ps->client, REG_ALSPSCONTROL);
		if (tmp < 0 )  
			printk( "I2C read error!!!\n");

		//set to 2X gain
		tmp = PS_ALS_SET_ALSPS_CONTROL; 
		result =  i2c_smbus_write_byte_data(als_ps->client, REG_ALSPSCONTROL, tmp);
		if (result < 0 )  
			printk( "I2C write error!!!\n");

		//enabel als
		enable_data = enable_data | 0x80;
		result =  i2c_smbus_write_byte_data(als_ps->client, REG_MODECONTROL, enable_data);
		if (result  < 0 )  
			printk( "I2C write error!!!\n");

		printk( "rpr521 als raw data : change gain to 2X\n");
		changed = 1;
	}

	//if current lux < ALS_AUTO_LUX_LOW, change gain to 64x
	if(als_ps->als_data < ALS_AUTO_LUX_LOW && als_ps->last_als_data >= ALS_AUTO_LUX_LOW)
	{
		//disable als
		enable_data = i2c_smbus_read_byte_data(als_ps->client, REG_MODECONTROL);
		if ( enable_data < 0 )  
			printk( "I2C read error!!!\n");

		enable_data = enable_data & 0x7f;

		result =  i2c_smbus_write_byte_data(als_ps->client, REG_MODECONTROL, enable_data);
		if (result < 0)  
			printk( "I2C write error!!!\n");


		//read als current gain data
		tmp = i2c_smbus_read_byte_data(als_ps->client, REG_ALSPSCONTROL);
		if (tmp < 0 )  
			printk( "I2C read error!!!\n");

		//set to 64X gain
		tmp = PS_ALS_SET_ALSPS_ALS_64X; 
		result =  i2c_smbus_write_byte_data(als_ps->client, REG_ALSPSCONTROL, tmp);
		if (result < 0 )  
			printk( "I2C write error!!!\n");

		//enabel als
		enable_data = enable_data | 0x80;
		result =  i2c_smbus_write_byte_data(als_ps->client, REG_MODECONTROL, enable_data);
		if (result  < 0 )  
			printk( "I2C write error!!!\n");

		printk( "rpr521 als raw data : change gain to 64X\n");
		changed = 1;
	}

	if(changed == 1)
		mdelay(100);

	return changed;
}

/* ALS polling routine */
static void rpr521_als_polling_work_handler(struct work_struct *work)
{
	struct ALS_PS_DATA *als_ps = container_of(work, struct ALS_PS_DATA, als_dwork.work);
	struct i2c_client *client = als_ps->client;
	int tmp = 0, tmp1;
	ktime_t timestamp;

	timestamp = ktime_get_boottime();

	tmp = i2c_smbus_read_word_data(client, REG_ALSDATA0);
	if (tmp < 0)
		pr_debug("%s: i2c read data0 fail.\n", __func__);
	
	als_ps->als_data0_raw = (unsigned short)tmp;
	tmp = i2c_smbus_read_word_data(client, REG_ALSDATA1);
	if (tmp < 0)
		pr_debug("%s: i2c read data1 fail.\n", __func__);

	als_ps->als_data1_raw = (unsigned short)tmp;

	/* Theorically it is not necesssary to do so,
	* but I just want to avoid any potential error.  -- Andy 2012.6.6
	*/
	tmp = i2c_smbus_read_byte_data(client, REG_ALSPSCONTROL);
	if (tmp < 0)
		pr_debug("%s: i2c read gain fail.\n", __func__);

	tmp = (tmp & 0x3C) >> 2;
	tmp1 = tmp;
	als_ps->gain0 = gain_table[tmp].DATA0;
	als_ps->gain1 = gain_table[tmp].DATA1;

	tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
	pr_debug("REG_MODECONTROL=%x\n", tmp);

	if (tmp < 0)
		pr_debug("%s: i2c read time fail.\n", __func__);

	tmp = tmp & 0xF;
	als_ps->als_time = mode_table[tmp].ALS;

	als_ps->als_data = 
		calc_rohm_als_data(als_ps->als_data0_raw, als_ps->als_data1_raw, als_ps->gain0, als_ps->gain1, als_ps->als_time) / 1000;
	//if (als_ps->als_data == 0)
	//	als_ps->als_data++;

#if ALS_GAIN_AUTO_CHANGE
	if((rpr521_change_gain_dynamic(als_ps)) == 1)
		goto gain_changed;
#endif

	als_ps->als_level = rpr521_als_data_to_level(als_ps->als_data);

	pr_debug("rpr521 als report: data0 = %d, data1 = %d\n",
		als_ps->als_data0_raw, als_ps->als_data1_raw);
	pr_debug("rpr521 als report: gain0 = %d, gain1 = %d.\n",
		als_ps->gain0, als_ps->gain1);
	pr_debug("rpr521 als report: time = %d, lux = %d, level = %d.\n",
		als_ps->als_time, als_ps->als_data, als_ps->als_level);

	tmp = i2c_smbus_read_word_data(client, REG_PSDATA);
	pr_debug("REG_PSDATA=%x\n", tmp);

	if (als_ps->als_data != CALC_ERROR)
	{
		input_report_abs(als_ps->input_dev_als, ABS_MISC, als_ps->als_level);
		input_event(als_ps->input_dev_als, EV_SYN, SYN_TIME_SEC, ktime_to_timespec(timestamp).tv_sec);
		input_event(als_ps->input_dev_als, EV_SYN, SYN_TIME_NSEC, ktime_to_timespec(timestamp).tv_nsec);
		input_sync(als_ps->input_dev_als);
	}
#if ALS_GAIN_AUTO_CHANGE
gain_changed:
	als_ps->last_als_data = als_ps->als_data;
#endif

	schedule_delayed_work(&als_ps->als_dwork, msecs_to_jiffies(als_ps->als_poll_delay));
}

/* PS interrupt routine */
static void rpr521_ps_int_work_handler(struct work_struct *work)
{
	struct ALS_PS_DATA *als_ps = container_of((struct delayed_work *)work, struct ALS_PS_DATA, dwork);
	struct i2c_client *client = als_ps->client;
	int tmp;
	ktime_t timestamp;

	pr_debug("rpr521_ps_int_work_handler\n");

	timestamp = ktime_get_boottime();

	tmp =  i2c_smbus_read_byte_data(client, REG_INTERRUPT);
	if (tmp < 0) {
		pr_debug("%s: i2c read interrupt status fail.\n", __func__);
		goto err_exit;
	}
	
	if (tmp & PS_INT_MASK) {
		tmp = i2c_smbus_read_byte_data(client, REG_ALSPSCONTROL);
		if (tmp < 0) {
			pr_err("%s:read ir current fail.\n", __func__);
			goto err_exit;
		}
		als_ps->ledcurrent = tmp & 0x3;

		tmp = i2c_smbus_read_word_data(client, REG_PSDATA);
		if (tmp < 0) {
			pr_debug("%s: i2c read ps data fail.\n", __func__);
			goto err_exit;
		}
		als_ps->ps_data_raw = (unsigned short)tmp;
		als_ps->ps_data = calc_rohm_ps_data(als_ps->ps_data_raw);

		if (als_ps->ps_data > als_ps->ps_th_h) {
			tmp = i2c_smbus_read_byte_data(client, REG_PERSISTENCE);
			if (tmp < 0) {
				pr_debug("%s:read current fail.\n", __func__);
				goto err_exit;
			}
			if ((tmp>>6) == INFRARED_LOW) {
				als_ps->ps_direction = 0;
#ifdef _AUTO_THRESHOLD_CHANGE_
				rpr521_set_ps_threshold_high(client, REG_PSTH_MAX);
				rpr521_set_ps_threshold_low(client, als_ps->ps_th_l_back);
#endif
			} else{
	/* if infra-red is high, report far away */
				if ( als_ps->ps_direction != 1 ){
					als_ps->ps_direction = 1; //get ps status
#ifdef _AUTO_THRESHOLD_CHANGE_
					rpr521_set_ps_threshold_high(client, als_ps->ps_th_h_back);
					rpr521_set_ps_threshold_low(client, 0);
#endif
				}
			}//end INFRARED_LOW judge
		} else if (als_ps->ps_data < als_ps->ps_th_l) {
			als_ps->ps_direction = 1;
#ifdef _AUTO_THRESHOLD_CHANGE_
			rpr521_set_ps_threshold_high(client, als_ps->ps_th_h_back);
			rpr521_set_ps_threshold_low(client, 0);
#endif
		}

		tmp = i2c_smbus_read_byte_data(client, REG_PERSISTENCE);
		if (tmp < 0) {
			pr_debug("%s: i2c read persistence fail.\n", __func__);
			goto err_exit;
		}

		pr_info("PS:raw_data=%d, data=%d, direction=%d, 0x43=%d.\n",
			als_ps->ps_data_raw, als_ps->ps_data, als_ps->ps_direction, tmp);

		pr_info("ps_high = %d, ps_low = %d, ps_high_back = %d, ps_low_back = %d.\n",
			i2c_smbus_read_word_data(client, REG_PSTH), i2c_smbus_read_word_data(client, REG_PSTL), als_ps->ps_th_h_back, als_ps->ps_th_l_back);

		input_report_abs(als_ps->input_dev_ps, ABS_DISTANCE, als_ps->ps_direction);
		input_event(als_ps->input_dev_ps, EV_SYN, SYN_TIME_SEC, ktime_to_timespec(timestamp).tv_sec);
		input_event(als_ps->input_dev_ps, EV_SYN, SYN_TIME_NSEC, ktime_to_timespec(timestamp).tv_nsec);
		input_sync(als_ps->input_dev_ps);
		printk("rpr521 %s report %d:%s\n", __func__, als_ps->ps_direction, als_ps->ps_direction?"FAR":"NEAR");
	} else{
		pr_debug("%s: unknown interrupt source.\n", __func__);
	}

	enable_irq(client->irq);
	return;
err_exit:
	enable_irq(client->irq);
}

/* assume this is ISR */
static irqreturn_t rpr521_interrupt(int vec, void *info)
{
	struct i2c_client *client = (struct i2c_client *)info;
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	disable_irq_nosync(client->irq);
	rpr521_reschedule_work(als_ps, 0);

	return IRQ_HANDLED;
}

static int rpr521_enable_als_sensor(struct i2c_client *client, int val)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	unsigned long flags;
	int tmp, rc;

	printk("%s: val=%d\n", __func__, val);

	if ((val != 0) && (val != 1)) {
		pr_err("%s: invalid value (val = %d)\n", __func__, val);
		return -EINVAL;
	}

	if (val == 1) {
		if(als_ps->enable_als_sensor == 0 && als_ps->enable_ps_sensor == 0) {
			als_ps->last_als_data = ALS_AUTO_LUX_LOW + 10; // als_last_data original data should be bigger than ALS_AUTO_LUX_LOW.
			rc = rpr_power_on(als_ps, true);
			if(rc) {
				dev_err(&client->dev, "power on failed");
				return rc;  
			}

			rc = rpr521_init_device(client);
			if(rc) {
				dev_err(&client->dev, "device init failed");
				return rc;
			}
		}

		if (als_ps->enable_als_sensor == 0) {
			als_ps->enable_als_sensor = 1;

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			pr_debug("%s: tmp=%x\n", __func__, tmp);
			tmp = tmp | 0x80;
			rpr521_set_enable(client, tmp);
		}

		spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);
		cancel_delayed_work(&als_ps->als_dwork);
		schedule_delayed_work(&als_ps->als_dwork, msecs_to_jiffies(als_ps->als_poll_delay));
		spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
	} else{
		if (als_ps->enable_als_sensor == 1) {
			als_ps->enable_als_sensor = 0;
			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			tmp = tmp & (~0x80);
			rpr521_set_enable(client, tmp);
		}

		spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);
		cancel_delayed_work(&als_ps->als_dwork);
		spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
	}

	if(als_ps->enable_als_sensor == 0 && als_ps->enable_ps_sensor == 0) {
		rc = rpr_power_on(als_ps, false);
		if (rc) {
			dev_err(&client->dev, "power on failed");
			return rc;  			
		}
	}

	return 0;
}

/*************** SysFS Support ******************/
static ssize_t rpr521_show_enable_ps_sensor(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	return snprintf(buf, PAGE_SIZE, "%d\n", (int)als_ps->enable_ps_sensor);
}

static ssize_t rpr521_store_enable_ps_sensor(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	unsigned long val;
	int tmp, error;

	error = kstrtoul(buf, 10, &val);
	if (error)
		return error;

	pr_info("rpr521 enable PS sensor -> %ld\n", val);

	if ((val != 0) && (val != 1)) {
		pr_debug("%s:store unvalid value=%ld\n", __func__, val);
		return count;
	}

	if (val == 1) {
		if (als_ps->enable_ps_sensor == 0) {
			als_ps->enable_ps_sensor = 1;

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			pr_debug("%s: tmp=%x\n", __func__, tmp);
			tmp = tmp | 0x40;
			rpr521_set_enable(client, tmp);
		}
	} else{
		if (als_ps->enable_ps_sensor == 1) {
			als_ps->enable_ps_sensor = 0;

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			tmp = tmp & (~0x40);
			rpr521_set_enable(client, tmp);
		}
	}

	return count;
}

static ssize_t rpr521_show_enable_als_sensor(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	return snprintf(buf, PAGE_SIZE, "%d\n", (int)als_ps->enable_als_sensor);
}

static ssize_t rpr521_store_enable_als_sensor(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	unsigned long flags;
	unsigned long val;
	int tmp, error;
	struct i2c_client *client = to_i2c_client(dev);
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	error = kstrtoul(buf, 10, &val);
	if (error)
		return error;

	if ((val != 0) && (val != 1)) {
		pr_debug("%s: enable als sensor=%ld\n", __func__, val);
		return count;
	}

	if (val == 1) {
		/* turn on light  sensor */
		if (als_ps->enable_als_sensor == 0) {
			als_ps->enable_als_sensor = 1;

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			pr_debug("%s: tmp=%x\n", __func__, tmp);
			tmp = tmp | 0x80;
			rpr521_set_enable(client, tmp);
	        }

		spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);
		cancel_delayed_work(&als_ps->als_dwork);
		schedule_delayed_work(&als_ps->als_dwork, msecs_to_jiffies(als_ps->als_poll_delay));
		spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
	} else{
		if (als_ps->enable_als_sensor == 1) {
			als_ps->enable_als_sensor = 0;

			tmp = i2c_smbus_read_byte_data(client, REG_MODECONTROL);
			tmp = tmp & (~0x80);
			rpr521_set_enable(client, tmp);
		}

		spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);
		cancel_delayed_work(&als_ps->als_dwork);
		spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
	}

	return count;
}

static int rpr521_als_set_enable(struct sensors_classdev *sensors_cdev, unsigned int enable)
{
	struct ALS_PS_DATA *als_ps = container_of(sensors_cdev, struct ALS_PS_DATA, als_cdev);

	if ((enable != 0) && (enable != 1)) {
		pr_err("%s: invalid value(%d)\n", __func__, enable);
		return -EINVAL;
	}

	return rpr521_enable_als_sensor(als_ps->client, enable);
}

static int rpr521_ps_set_enable(struct sensors_classdev *sensors_cdev, unsigned int enable)
{
	struct ALS_PS_DATA *als_ps = container_of(sensors_cdev, struct ALS_PS_DATA, ps_cdev);

	if ((enable != 0) && (enable != 1)) {
		pr_err("%s: invalid value(%d)\n", __func__, enable);
		return -EINVAL;
	}

	return rpr521_enable_ps_sensor(als_ps->client, enable);
}
/******************************************************************************/

static ssize_t rpr521_show_als_poll_delay(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	return snprintf(buf, PAGE_SIZE, "%d\n", (int)als_ps->als_poll_delay*1000);
}

static ssize_t rpr521_store_als_poll_delay(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
	struct i2c_client *client = to_i2c_client(dev);
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
	unsigned long val;
	int error;

	error = kstrtoul(buf, 10, &val);
	if (error)
		return error;

	if (val < PS_ALS_SET_MIN_DELAY_TIME * 1000)
		val = PS_ALS_SET_MIN_DELAY_TIME * 1000;

	als_ps->als_poll_delay = val / 1000;

	if (als_ps->enable_als_sensor == 1) {
		unsigned long flags;
		spin_lock_irqsave(&als_ps->update_lock.wait_lock, flags);
		cancel_delayed_work(&als_ps->als_dwork);
		schedule_delayed_work(&als_ps->als_dwork, msecs_to_jiffies(als_ps->als_poll_delay));
		spin_unlock_irqrestore(&als_ps->update_lock.wait_lock, flags);
	}

	return count;
}

static int rpr521_als_poll_delay(struct sensors_classdev *sensors_cdev, unsigned int delay_msec)
{
	struct ALS_PS_DATA *als_ps = container_of(sensors_cdev, struct ALS_PS_DATA, als_cdev);
	rpr521_set_als_poll_delay(als_ps->client, delay_msec);
	
	return 0;
}

static ssize_t rpr521_show_als_data(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    int tmp;
    int tmp1;
    tmp = i2c_smbus_read_word_data(client, REG_ALSDATA0);
    tmp1 = i2c_smbus_read_word_data(client, REG_ALSDATA1);

    return snprintf(buf, PAGE_SIZE, "%d %d\n", tmp, tmp1);
}

static ssize_t rpr521_show_ps_data(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    int tmp = 0;
    tmp = i2c_smbus_read_word_data(client, REG_PSDATA);

    return snprintf(buf, PAGE_SIZE, "%d\n", tmp);
}

static ssize_t rpr521_show_ps_thres_high(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    int ps_data = 0, ps_high = 0, ps_low = 0;

    ps_data = i2c_smbus_read_word_data(client, REG_PSDATA);
    if (ps_data < 0) {
        pr_debug("%s: i2c read led current fail.\n", __func__);
        return -EPERM;
    }

    ps_high = i2c_smbus_read_word_data(client, REG_PSTH);
    if (ps_high < 0) {
        pr_debug("%s: i2c read led current fail.\n", __func__);
        return -EPERM;
    }

    ps_low = i2c_smbus_read_word_data(client, REG_PSTL);
    if (ps_low < 0) {
        pr_debug("%s: i2c read led current fail.\n", __func__);
        return -EPERM;
    }

    return snprintf(buf, PAGE_SIZE, "%d %d %d\n", ps_data, ps_high, ps_low);
}

static ssize_t rpr521_store_ps_thres_high(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
    /*unsigned long val = simple_strtoul(buf, NULL, 10);*/
    unsigned long val;
    int    error;

    error = kstrtoul(buf, 10, &val);
    if (error)
        return error;

    if (!(rpr521_set_ps_threshold_high(client, val)))
        als_ps->ps_th_h_back = als_ps->ps_th_h;

    return count;
}

static ssize_t rpr521_show_ps_thres_low(struct device *dev,
        struct device_attribute *attr, char *buf)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

    return snprintf(buf, PAGE_SIZE, "%d\n", (int)als_ps->ps_th_l);
}

static ssize_t rpr521_store_ps_thres_low(struct device *dev,
        struct device_attribute *attr,
        const char *buf, size_t count)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);
    /*unsigned long val = simple_strtoul(buf, NULL, 10);*/
    unsigned long val;
    int error;

    error = kstrtoul(buf, 10, &val);
    if (error)
        return error;

    if (!(rpr521_set_ps_threshold_low(client, val)))
        als_ps->ps_th_l_back = als_ps->ps_th_l;

    return count;
}

static ssize_t rpr521_show_type(struct device *dev,
        struct device_attribute *attr,
        char *buf){
    struct i2c_client *client = to_i2c_client(dev);
    struct ALS_PS_DATA *data = i2c_get_clientdata(client);

    return snprintf(buf, PAGE_SIZE, "%d\n", (int)data->type);
}

static ssize_t rpr521_show_allreg(struct device *dev, struct device_attribute *attr, char *buf)
{

    struct i2c_client *client = to_i2c_client(dev);
    struct ALS_PS_DATA *data = i2c_get_clientdata(client);

    ssize_t len = 0;

    if(!client || !data){
        len += snprintf(buf+len, PAGE_SIZE-len, "obj is null!!\n");
        return len;
    }

    len += snprintf(buf+len, PAGE_SIZE-len,
            "You can read/write a register just like the follow:\n        read:  echo \"r 0x40     \" > reg\n        write: ehco \"w 0x40 0xFF\" > reg\n        para:  echo \"para       \" > reg\n        (Use dmesg to see kernel log)\n\n");

    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_SYSTEMCONTROL       , rpr0521_register_dump( data,  REG_SYSTEMCONTROL      ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_MODECONTROL         , rpr0521_register_dump( data,  REG_MODECONTROL        ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSPSCONTROL        , rpr0521_register_dump( data,  REG_ALSPSCONTROL       ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PERSISTENCE         , rpr0521_register_dump( data,  REG_PERSISTENCE        ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSDATA              , rpr0521_register_dump( data,  REG_PSDATA             ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSDATA_LSB          , rpr0521_register_dump( data,  REG_PSDATA_LSB         ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSDATA_MBS          , rpr0521_register_dump( data,  REG_PSDATA_MBS         ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0            , rpr0521_register_dump( data,  REG_ALSDATA0           ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0_LSB        , rpr0521_register_dump( data,  REG_ALSDATA0_LSB       ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0_MBS        , rpr0521_register_dump( data,  REG_ALSDATA0_MBS       ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA1            , rpr0521_register_dump( data,  REG_ALSDATA1           ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA1_LSB        , rpr0521_register_dump( data,  REG_ALSDATA1_LSB       ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA1_MBS        , rpr0521_register_dump( data,  REG_ALSDATA1_MBS       ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_INTERRUPT           , rpr0521_register_dump( data,  REG_INTERRUPT          ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSTH                , rpr0521_register_dump( data,  REG_PSTH               ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSTH_LSB            , rpr0521_register_dump( data,  REG_PSTH_LSB           ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSTH_MBS            , rpr0521_register_dump( data,  REG_PSTH_MBS           ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSTL                , rpr0521_register_dump( data,  REG_PSTL               ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSTL_LSB            , rpr0521_register_dump( data,  REG_PSTL_LSB           ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_PSTL_MBS            , rpr0521_register_dump( data,  REG_PSTL_MBS           ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0TH          , rpr0521_register_dump( data,  REG_ALSDATA0TH         ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0TH_LSB      , rpr0521_register_dump( data,  REG_ALSDATA0TH_LSB     ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0TH_MBS      , rpr0521_register_dump( data,  REG_ALSDATA0TH_MBS     ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0TL          , rpr0521_register_dump( data,  REG_ALSDATA0TL         ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0TL_LSB      , rpr0521_register_dump( data,  REG_ALSDATA0TL_LSB     ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_ALSDATA0TL_MBS      , rpr0521_register_dump( data,  REG_ALSDATA0TL_MBS     ));
    len += snprintf(buf+len, PAGE_SIZE-len, " 0x%02x 0x%02x\n", REG_MANUFACT_ID         , rpr0521_register_dump( data,  REG_MANUFACT_ID        ));

    return len;
}


static ssize_t rpr521_store_reg(struct device *dev, struct device_attribute *attr, const char *buf, size_t count)
{
    struct i2c_client *client = to_i2c_client(dev);
    struct ALS_PS_DATA *data = i2c_get_clientdata(client);

#define MAX_LENGTH (3)

    int reg , i2c_data;
    int i = 0;
    int ret = 0;

    char * str_dest[MAX_LENGTH] = {0};
    char str_src[128];

    char delims[] = " ";
    char *str_result = NULL;
    char *cur_str = str_src;

    if(!data){
        printk("obj is null !!!\n");
        return 0;
    }

    memcpy(str_src, buf, count);
    printk("Your input buf is: %s\n", str_src );

    //spilt buf by space(" "), and seperated string are saved in str_src[]
    while(( str_result = strsep( &cur_str, delims ))) {
        if( i < MAX_LENGTH){  //max length should be 3
            str_dest[i++] = str_result;
        }
        else{
            //printk("break\n");
            break;
        }
    }

    if (!strncmp(str_dest[0], "r", 1)){
        reg = simple_strtol(str_dest[1], NULL, 16);

        //check reg valid
        if(((reg&0xFF) > REG_ALSDATA0TL_MBS) || ((reg&0xFF) < REG_SYSTEMCONTROL)){
            printk("reg=0x%x is out of range !!!\n", reg );
            return -1;
        }

        //read i2c data
        rpr0521_register_dump(data, reg&0xFF);
    }else if (!strncmp(str_dest[0], "w",  1)) {
        reg      = simple_strtol(str_dest[1], NULL, 16);
        i2c_data = simple_strtol(str_dest[2], NULL, 16);

        //check reg valid
        if(((reg&0xFF) > REG_ALSDATA0TL_MBS) || ((reg&0xFF) < REG_SYSTEMCONTROL)){
            printk("reg=0x%x is out of range !!!\n", reg );
            return -1;
        }

        //write i2c data
        ret = i2c_smbus_write_byte_data(data->client, reg&0xFF, i2c_data&0xFF);
        if (ret < 0) {
            printk( " I2C read error !!!  \n" );
            return -1;
        }
        printk("writing...reg=0x%x, i2c_data=0x%x success\n", reg, i2c_data);
    }else if(!strncmp(str_dest[0], "para",  4)){  //print parameter
        int i;
        for(i=0;i < COEFFICIENT; i++){
            printk ("data0_coefficient[%d] = %5lu, ", i, data0_coefficient[i]);
            printk ("data1_coefficient[%d] = %5lu, ", i, data1_coefficient[i]);
            printk ("judge_coefficient[%d] = %5lu, ", i, judge_coefficient[i]);
            printk("\n");
        }
    } else{
        printk("Please input right format: \"r 0x40\", \"w 0x40 0xFF\"\n");
    }

    printk( "rpr0521_store_reg count=%d\n", (int)count);

    return count;
}

static DEVICE_ATTR(als_poll_delay,  0660, rpr521_show_als_poll_delay, rpr521_store_als_poll_delay);
static DEVICE_ATTR(enable_als_sensor,  0660, rpr521_show_enable_als_sensor, rpr521_store_enable_als_sensor);
static DEVICE_ATTR(enable_ps_sensor,  0660, rpr521_show_enable_ps_sensor, rpr521_store_enable_ps_sensor);
static DEVICE_ATTR(ps_thres_high, 0660, rpr521_show_ps_thres_high, rpr521_store_ps_thres_high);
static DEVICE_ATTR(ps_thres_low,  0660, rpr521_show_ps_thres_low, rpr521_store_ps_thres_low);
static DEVICE_ATTR(als_data, S_IRUGO, rpr521_show_als_data, NULL);
static DEVICE_ATTR(ps_data, S_IRUGO, rpr521_show_ps_data, NULL);
static DEVICE_ATTR(type, S_IRUGO, rpr521_show_type, NULL);
static DEVICE_ATTR(reg, 0660, rpr521_show_allreg, rpr521_store_reg);

static struct attribute *rpr521_attributes[] = {
	&dev_attr_enable_ps_sensor.attr,
	&dev_attr_enable_als_sensor.attr,
	&dev_attr_als_poll_delay.attr,
	&dev_attr_ps_thres_high.attr,
	&dev_attr_ps_thres_low.attr,
	&dev_attr_als_data.attr,
	&dev_attr_ps_data.attr,
	&dev_attr_type.attr,
	&dev_attr_reg.attr,
	NULL
};

static const struct attribute_group rpr521_attr_group = {
	.attrs = rpr521_attributes,
};

static void rpr521_parse_coefficient(struct device_node *np)
{
	int rc = 0, i = 0;
	u32 coefficient[3*COEFFICIENT] = {0};

	rc = of_property_read_u32_array(np, "rpr0521c,coefficient", coefficient, 3*COEFFICIENT);
	if (rc == 0)
	{
		for(i=0; i<COEFFICIENT; i++)
		{
		    data0_coefficient[i] = coefficient[i];
		    data1_coefficient[i] = coefficient[i+COEFFICIENT];
		    judge_coefficient[i] = coefficient[i+2*COEFFICIENT];
		}			
	}

	printk("%s coeffient now : data0_coefficient: %ld %ld %ld %ld data1_coefficient: %ld %ld %ld %ld judge_coefficient: %ld %ld %ld %ld\n", __func__, 
		data0_coefficient[0], data0_coefficient[1], data0_coefficient[2], data0_coefficient[3], 
		data1_coefficient[0], data1_coefficient[1], data1_coefficient[2], data1_coefficient[3],
		judge_coefficient[0], judge_coefficient[1], judge_coefficient[2], judge_coefficient[3]);
}

static int sensor_parse_dt(struct device *dev, struct ALS_PS_DATA *als_ps)
{
	unsigned int tmp;
	int rc = 0;
	struct device_node *np = dev->of_node;
	struct i2c_client *client = als_ps->client;

	/* irq gpio */
	als_ps->irq_gpio = of_get_named_gpio_flags(np, "rpr0521c,irq-gpio", 0, &als_ps->irq_gpio_flags);
	if (als_ps->irq_gpio < 0)
	return als_ps->irq_gpio;

	if (gpio_is_valid(als_ps->irq_gpio)) {
		rc = gpio_request(als_ps->irq_gpio, "rpr_irq_gpio");
		if (rc)
			dev_err(&client->dev, "irq gpio request failed");

		rc = gpio_direction_input(als_ps->irq_gpio);
		if (rc)
			dev_err(&client->dev, "set_direction for irq gpio failed\n");
	}

	/* ps tuning data*/
	rc = of_property_read_u32(np, "rpr0521c,prox_th_min", &tmp);
	if (rc) {
		dev_err(dev, "Unable to read prox_th_min\n");
		return rc;
	}
	als_ps->ps_th_l = tmp;

	rc = of_property_read_u32(np, "rpr0521c,prox_th_max", &tmp);
	if (rc) {
		dev_err(dev, "Unable to read prox_th_max\n");
		return rc;
	}
	als_ps->ps_th_h = tmp;

	rc = of_property_read_u32(np, "rpr0521c,ps_3cm_delta", &tmp);
	if (rc) {
		dev_err(dev, "Unable to read ps_3cm_delta\n");
		return rc;
	} 
	als_ps->ps_3cm_delta = tmp;

	rc = of_property_read_u32(np, "rpr0521c,ps_5cm_delta", &tmp);
	if (rc) {
		dev_err(dev, "Unable to read ps_5cm_delta\n");
		return rc;
	} 
	als_ps->ps_5cm_delta = tmp;

	rc = of_property_read_u32(np, "rpr0521c,power_on_max_ct", &tmp);
	if (rc) {
		dev_err(dev, "Unable to read power_on_max_ct\n");
		return rc;
	} 
	als_ps->power_on_max_ct = tmp;

	rpr521_parse_coefficient(np);
	return 0;
}

/* lijiangshuo add for proc system start */
static int rpr521_proc_show(struct seq_file *m, void *v)
{
        return seq_printf(m, "0x%x\n", chip_id);
}
static int rpr521_proc_open(struct inode *inode, struct file *file)
{
        return single_open(file, rpr521_proc_show, NULL);
}

static const struct file_operations rpr521_proc_fops = {
        .open           = rpr521_proc_open,
        .read           = seq_read,
        .llseek         = seq_lseek,
        .release        = single_release,
};

static void create_rpr521_info_proc_file(void)
{
	rpr521_info_proc_file = proc_create("driver/alsprx", 0644, NULL, &rpr521_proc_fops);
	if (!rpr521_info_proc_file) 
	{
		printk(KERN_INFO "rpr521 alsprx proc file create failed!\n");
	}
}

static void remove_rpr521_info_proc_file(void)
{
	if(rpr521_info_proc_file){
		remove_proc_entry("driver/alsprx", NULL);
		rpr521_info_proc_file = NULL;
	}
}
/* lijiangshuo add for proc system end */

static int rpr521_probe(struct i2c_client *client, const struct i2c_device_id *id)
{
	int err = 0, dev_id, ret;
	struct i2c_adapter *adapter = to_i2c_adapter(client->dev.parent);
	struct ALS_PS_DATA *als_ps;

	printk("%s probe started.\n", __func__);

	if (!i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE)) {
		err = -EIO;
		goto exit;
	}

	als_ps = kzalloc(sizeof(struct ALS_PS_DATA), GFP_KERNEL);
	if (!als_ps) {
		err = -ENOMEM;
		goto exit;
	}
	
	als_ps->client = client;
	i2c_set_clientdata(client, als_ps);

	err = sensor_parse_dt(&client->dev, als_ps);
	if (err) {
		pr_err("%s: sensor_parse_dt() err\n", __func__);
		return err;
	}

	err = rpr_power_init(als_ps, true);
	if (err)
		dev_err(&client->dev, "power init failed");

	err = rpr_power_on(als_ps, true);
	if (err)
		dev_err(&client->dev, "power on failed");

	dev_id = i2c_smbus_read_byte_data(client, REG_MANUFACT_ID);
	if (dev_id != 0xE0) {
		ret = -EPERM;
		goto exit_kfree;
	}
	als_ps->type = 1;
	chip_id = dev_id; // lijiangshuo add for proc system
	printk("%s: id(0x%x), this is rpr521!\n", __func__, dev_id);

	mutex_init(&als_ps->update_lock);
	INIT_DELAYED_WORK(&als_ps->dwork, rpr521_ps_int_work_handler);
	INIT_DELAYED_WORK(&als_ps->als_dwork, rpr521_als_polling_work_handler);

	/* Initialize the RPR400 chip */
	err = rpr521_init_client(client);
	if (err)
		goto exit_kfree;

	als_ps->als_poll_delay = PS_ALS_SET_MIN_DELAY_TIME;

	/* Register to Input Device */
	als_ps->input_dev_als = input_allocate_device();
	if (!als_ps->input_dev_als) {
		err = -ENOMEM;
		pr_debug("%s: Failed to allocate input device als\n", __func__);
		goto exit_kfree;
	}

	als_ps->input_dev_ps = input_allocate_device();
	if (!als_ps->input_dev_ps) {
		err = -ENOMEM;
		pr_debug("%s: Failed to allocate input device ps\n", __func__);
		goto exit_free_dev_als;
	}

	input_set_drvdata(als_ps->input_dev_ps, als_ps);
	input_set_drvdata(als_ps->input_dev_als, als_ps);
	set_bit(EV_ABS, als_ps->input_dev_als->evbit);
	set_bit(EV_ABS, als_ps->input_dev_ps->evbit);
	input_set_abs_params(als_ps->input_dev_als, ABS_MISC, 0, ROHM_PSALS_ALSMAX, 0, 0);
	input_set_abs_params(als_ps->input_dev_ps, ABS_DISTANCE, 0, ROHM_PSALS_PSMAX, 0, 0);
	als_ps->input_dev_als->name = "lightsensor";
	als_ps->input_dev_ps->name = "proximitysensor";
	als_ps->input_dev_als->id.bustype = BUS_I2C;
	als_ps->input_dev_als->dev.parent = &als_ps->client->dev;
	als_ps->input_dev_ps->id.bustype = BUS_I2C;
	als_ps->input_dev_ps->dev.parent = &als_ps->client->dev;

	err = input_register_device(als_ps->input_dev_als);
	if (err) {
		err = -ENOMEM;
		pr_debug("%s:register input device als fail: %s\n", __func__, als_ps->input_dev_als->name);
		goto exit_free_dev_ps;
	}

	err = input_register_device(als_ps->input_dev_ps);
	if (err) {
		err = -ENOMEM;
		pr_debug("%s:register input device ps fail: %s\n", __func__, als_ps->input_dev_ps->name);
		goto exit_unregister_dev_als;
	}

	/* Register sysfs hooks */
	err = sysfs_create_group(&client->dev.kobj, &rpr521_attr_group);
	if (err) {
		pr_debug("%s sysfs_create_groupX\n", __func__);
		goto exit_unregister_dev_ps;
	}

	if (request_irq(client->irq, rpr521_interrupt, IRQF_TRIGGER_LOW, RPR521_DRV_NAME, (void *)client))// IRQF_TRIGGER_FALLING
	{
		pr_debug("%s Could not allocate rpr521_INT !\n", __func__);
		goto exit_remove_sysfs_group;
	}

	irq_set_irq_wake(client->irq, 1);
	enable_irq(client->irq);

	/* Register to sensors class */
	als_ps->als_cdev = sensors_light_cdev;
	als_ps->als_cdev.sensors_enable = rpr521_als_set_enable;
	als_ps->als_cdev.sensors_poll_delay = rpr521_als_poll_delay;
	als_ps->ps_cdev = sensors_proximity_cdev;
	als_ps->ps_cdev.sensors_enable = rpr521_ps_set_enable;
	als_ps->ps_cdev.sensors_calibrate = rpr521_ps_calibrate;
	als_ps->ps_cdev.sensors_write_cal_params = rpr521_ps_write_calibrate;
	als_ps->ps_cdev.sensors_poll_delay = NULL,
	ret = sensors_classdev_register(&als_ps->input_dev_als->dev, &als_ps->als_cdev);
	if (ret) {
		pr_err("%s: Unable to register to sensors class: %d\n", __func__, ret);
		goto exit_free_irq;
	}
	ret = sensors_classdev_register(&als_ps->input_dev_ps->dev, &als_ps->ps_cdev);
	if (ret) {
		pr_err("%s: Unable to register to sensors class: %d\n", __func__, ret);
		goto exit_create_class_sysfs;
	}

/* lijiangshuo add for proc system start */
	if(0xff != chip_id)
		create_rpr521_info_proc_file();
/* lijiangshuo add for proc system end */

	err = rpr_power_on(als_ps, false);
	if (err)
		dev_err(&client->dev, "power off failed");

	printk("%s: INT No. %d", __func__, client->irq);
	return 0;

exit_create_class_sysfs:
	sensors_classdev_unregister(&als_ps->als_cdev);
exit_free_irq:
	free_irq(client->irq, client);
exit_remove_sysfs_group:
	sysfs_remove_group(&client->dev.kobj, &rpr521_attr_group);
exit_unregister_dev_ps:
	input_unregister_device(als_ps->input_dev_ps);
exit_unregister_dev_als:
	input_unregister_device(als_ps->input_dev_als);
exit_free_dev_ps:
	input_free_device(als_ps->input_dev_ps);
exit_free_dev_als:
	input_free_device(als_ps->input_dev_als);
exit_kfree:
	rpr_power_on(als_ps, false);
	kfree(als_ps);
exit:
    return err;
}

static int rpr521_remove(struct i2c_client *client)
{
	struct ALS_PS_DATA *als_ps = i2c_get_clientdata(client);

	input_unregister_device(als_ps->input_dev_als);
	input_unregister_device(als_ps->input_dev_ps);
	input_free_device(als_ps->input_dev_als);
	input_free_device(als_ps->input_dev_ps);
	free_irq(client->irq, client);
	sysfs_remove_group(&client->dev.kobj, &rpr521_attr_group);

	/* Power down the device */
	rpr521_set_enable(client, 0);

	kfree(als_ps);

	/* lijiangshuo add for proc system start */
	if(0xff != chip_id)
		remove_rpr521_info_proc_file();
	/* lijiangshuo add for proc system end */

	return 0;
}

static int rpr521_suspend(struct i2c_client *client, pm_message_t mesg)
{
	return 0;
}

static int rpr521_resume(struct i2c_client *client)
{
	return 0;
}

MODULE_DEVICE_TABLE(i2c, rpr521_id);

static const struct i2c_device_id rpr521_id[] = {
	{ "rpr521", 0 },
	{ }
};

static struct of_device_id rpr_match_table[] = {
	{ .compatible = "rohm,rpr0521c",},
	{ },
};

static struct i2c_driver rpr521_driver = {
	.driver = {
		.name    = RPR521_DRV_NAME,
		.owner    = THIS_MODULE,
		.of_match_table = rpr_match_table,
	},
	.suspend = rpr521_suspend,
	.resume    = rpr521_resume,
	.probe    = rpr521_probe,
	.remove    = rpr521_remove,
	.id_table = rpr521_id,
};

static int __init rpr521_init(void)
{
	return i2c_add_driver(&rpr521_driver);
}

static void __exit rpr521_exit(void)
{
	i2c_del_driver(&rpr521_driver);
}

MODULE_AUTHOR("Aaron_Liu@ROHM");
MODULE_DESCRIPTION("rpr521 ambient light + proximity sensor driver");
MODULE_LICENSE("GPL");
MODULE_VERSION(DRIVER_VERSION);

module_init(rpr521_init);
module_exit(rpr521_exit);
