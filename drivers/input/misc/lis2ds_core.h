/******************** (C) COPYRIGHT 2015 STMicroelectronics ********************
*
* File Name          : lis2ds_core.h
* Authors            : AMS - VMU - Application Team
*		     : Giuseppe Barba <giuseppe.barba@st.com>
*		     : Author is willing to be considered the contact and update
*		     : point for the driver.
* Version            : V.1.1.0
* Date               : 2015/Apr/17
* Description        : LIS2DS driver
*
********************************************************************************
*
* This program is free software; you can redistribute it and/or modify
* it under the terms of the GNU General Public License version 2 as
* published by the Free Software Foundation.
*
* THE PRESENT SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES
* OR CONDITIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED, FOR THE SOLE
* PURPOSE TO SUPPORT YOUR APPLICATION DEVELOPMENT.
* AS A RESULT, STMICROELECTRONICS SHALL NOT BE HELD LIABLE FOR ANY DIRECT,
* INDIRECT OR CONSEQUENTIAL DAMAGES WITH RESPECT TO ANY CLAIMS ARISING FROM THE
* CONTENT OF SUCH SOFTWARE AND/OR THE USE MADE BY CUSTOMERS OF THE CODING
* INFORMATION CONTAINED HEREIN IN CONNECTION WITH THEIR PRODUCTS.
*
********************************************************************************/
#include <linux/ktime.h>
#include <linux/sensors.h>
#include <linux/hrtimer.h>
#include <linux/workqueue.h>

#ifndef DRIVERS_INPUT_MISC_LIS2DS_CORE_H_
#define DRIVERS_INPUT_MISC_LIS2DS_CORE_H_

#define LIS2DS_DEV_NAME		"lis2ds"
#define LIS2DS_I2C_ADDR			0x1e

#define HZ_TO_PERIOD_NSEC(hz)	(1000 * 1000 * 1000 / ((u32)(hz)))
#define MS_TO_US(x)				({ typeof(x) _x = (x); ((_x) * \
							((typeof(x)) 1000));})
#define US_TO_NS(x)				(MS_TO_US(x))
#define MS_TO_NS(x)				(US_TO_NS(MS_TO_US(x)))
#define US_TO_MS(x)				({ typeof(x) _x = (x); ((_x) / \
							((typeof(x)) 1000));})
#define NS_TO_US(x)				(US_TO_MS(x))
#define NS_TO_MS(x)				(US_TO_MS(NS_TO_US(x)))

enum {
	LIS2DS_ACCEL = 0,
	LIS2DS_STEP_C,
	LIS2DS_STEP_D,
	LIS2DS_SENSORS_NUMB,
};

enum fifo_mode {
	BYPASS = 0,
	CONTINUOS,
};

#define LIS2DS_RX_MAX_LENGTH	500
#define LIS2DS_TX_MAX_LENGTH	500

#define G_MAX					17000
#define STEP_C_MAX				65536

#define to_dev(obj) container_of(obj, struct device, kobj)

struct reg_rw {
	u8 const address;
	u8 const init_val;
	u8 resume_val;
};

struct reg_r {
	const u8 address;
	const u8 init_val;
};

struct lis2ds_transfer_buffer {
	struct mutex buf_lock;
	u8 rx_buf[LIS2DS_RX_MAX_LENGTH];
	u8 tx_buf[LIS2DS_TX_MAX_LENGTH] ____cacheline_aligned;
};

struct lis2ds_data;

struct lis2ds_transfer_function {
	int (*write) (struct lis2ds_data *cdata, u8 reg_addr, int len, u8 *data,
		      bool b_lock);
	int (*read) (struct lis2ds_data *cdata, u8 reg_addr, int len, u8 *data,
		     bool b_lock);
};

struct lis2ds_sensor_data {
	struct lis2ds_data *cdata;
	const char* name;
	ktime_t timestamp;
	u8 enabled;
	u32 c_odr;
	u32 c_gain;
	u8 sindex;
	u8 dec_cnt;
	u8 skip_cnt;
	struct input_dev *input_dev;

	struct hrtimer hr_timer;
	unsigned int poll_interval;
	ktime_t ktime;
	struct work_struct input_work;

	u32 cal_x;
	u32 cal_y;
	u32 cal_z;
	int cal_result; // 0:OK, -1 failed
	char calibrate_buf[20];
};

struct lis2ds_data {
	const char *name;
	u8 drdy_int_pin;
	u8 selftest_status;
	u8 power_mode;
	u32 common_odr;
	struct mutex lock;
	int irq;
	s64 timestamp;

	struct sensors_classdev accel_cdev;
	struct sensors_classdev step_c_cdev;
	struct sensors_classdev step_d_cdev;

	struct workqueue_struct *lis2ds_workqueue;
	struct work_struct input_work;
	struct device *dev;
	struct lis2ds_sensor_data sensors[LIS2DS_SENSORS_NUMB];
	struct mutex bank_registers_lock;
	const struct lis2ds_transfer_function *tf;
	struct lis2ds_transfer_buffer tb;

	/* regulator data */
	bool power_on;
	struct regulator *vdd;
	struct regulator *vio;

	/* chip direction */
	u8 axis_map_x;
	u8 axis_map_y;
	u8 axis_map_z;
	bool negate_x;
	bool negate_y;
	bool negate_z;
};

int lis2ds_common_probe(struct lis2ds_data *cdata, int irq, u16 bustype);
void lis2ds_common_remove(struct lis2ds_data *cdata, int irq);

#ifdef CONFIG_PM
int lis2ds_common_suspend(struct lis2ds_data *cdata);
int lis2ds_common_resume(struct lis2ds_data *cdata);
#endif /* CONFIG_PM */

#endif /* DRIVERS_INPUT_MISC_LIS2DS_CORE_H_ */
