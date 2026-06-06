/* include/linux/i2c/rpr521_driver.h - ROHM rpr521 Linux kernel driver
 *
 * Copyright (C) 2012-2014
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

#ifndef __RPR0521C_DRIVER_H__
#define __RPR0521C_DRIVER_H__

 /*************** Definitions ******************/
/* GENERAL */
#define RPR521_DRV_NAME "rpr521"
#define DRIVER_VERSION    "1.0"

///////////////////////////////////////////////////////////////////////////
#define ALS_GAIN_AUTO_CHANGE                (1)        /* 1:  change gain dynamicly */
///////////////////////////////////////////////////////////////* 0:  don't change gain dynamicly*/

#define ALS_AUTO_LUX_HIGH                (600)  /* mlux, high level */
#define ALS_AUTO_LUX_LOW                 (500)   /* mlux, low level  */

#define CAL_NUM				99

/* RPR400 REGSTER */
#define REG_SYSTEMCONTROL         (0x40)
#define REG_MODECONTROL           (0x41)
#define REG_ALSPSCONTROL          (0x42)
#define REG_PERSISTENCE           (0x43)
#define REG_PSDATA                (0x44)
#define REG_PSDATA_LSB            (0x44)
#define REG_PSDATA_MBS            (0x45)
#define REG_ALSDATA0              (0x46)
#define REG_ALSDATA0_LSB          (0x46)
#define REG_ALSDATA0_MBS          (0x47)
#define REG_ALSDATA1              (0x48)
#define REG_ALSDATA1_LSB          (0x48)
#define REG_ALSDATA1_MBS          (0x49)
#define REG_INTERRUPT             (0x4A)
#define REG_PSTH                  (0x4B)
#define REG_PSTH_LSB              (0x4B)
#define REG_PSTH_MBS              (0x4C)
#define REG_PSTL                  (0x4D)
#define REG_PSTL_LSB              (0x4D)
#define REG_PSTL_MBS              (0x4E)
#define REG_ALSDATA0TH            (0x4F)
#define REG_ALSDATA0TH_LSB        (0x4F)
#define REG_ALSDATA0TH_MBS        (0x50)
#define REG_ALSDATA0TL            (0x51)
#define REG_ALSDATA0TL_LSB        (0x51)
#define REG_ALSDATA0TL_MBS        (0x52)
#define REG_MANUFACT_ID           (0x92)

/* SETTINGS */
#define CUT_UNIT        (1)
#define CALC_ERROR        (0x80000000)
#define MASK_LONG         (0xFFFFFFFF)
#define MASK_CHAR         (0xFF)
#define BOTH_STANDBY  (0)
#define ALS100MS  (0x5)
#define PS100MS   (0x3)
#define ALS100MS_PS50MS     (0x5)
#define BOTH100MS (0x6)
#define PS10MS       (0x1)
#define PS_EN         (1 << 6)
#define ALS_EN         (1 << 7)
#define LEDCURRENT_025MA    (0)
#define LEDCURRENT_050MA    (1)
#define LEDCURRENT_100MA    (2)
#define LEDCURRENT_200MA    (3)
#define ALSGAIN_X1X1        (0x0 << 2)
#define ALSGAIN_X1X2        (0x4 << 2)
#define ALSGAIN_X2X2        (0x5 << 2)
#define ALSGAIN_X64X64      (0xA << 2)
#define ALSGAIN_X128X64     (0xE << 2)
#define ALSGAIN_X128X128    (0xF << 2)
#define PSGAIN_X1           (0x0 << 4)
#define PSGAIN_X2           (0x1 << 4)
#define PSGAIN_X4           (0x2 << 4)
#define INFRARED_LOW        (0x0)
#define INFRARED_MID        (0x1)
#define INFRARED_HIGH       (0x3)
#define NORMAL_MODE         (0 << 4)
#define LOW_NOISE_MODE      (1 << 4)
#define PS_INT_MASK   (1 << 7)
#define ALS_INT_MASK  (1 << 6)
#define PS_THH_ONLY         (0 << 4)
#define PS_THH_BOTH_HYS     (1 << 4)
#define PS_THH_BOTH_OUTSIDE (2 << 4)
#define POLA_ACTIVEL        (0 << 3)
#define POLA_INACTIVEL      (1 << 3)
#define OUTPUT_ANYTIME      (0 << 2)
#define OUTPUT_LATCH        (1 << 2)
#define MODE_NONUSE         (0)
#define MODE_PROXIMITY      (1)
#define MODE_ILLUMINANCE    (2)
#define MODE_BOTH           (3)

/* RANGE */
#define REG_PSTH_MAX     (0xFFF)
#define REG_PSTL_MAX     (0xFFF)
#define PERSISTENCE_MAX     (0x2F)
#define GEN_READ_MAX  (19)
#define REG_ALSPSCTL_MAX    (0x7F)
#define REG_INTERRUPT_MAX   (0x2F)

/* INIT PARAM */
#define PS_ALS_SET_MODE_CONTROL   (PS_ONE_PULSE | BOTH100MS)
#define PS_ONE_PULSE           (0 << 5)
#define PS_ALS_SET_ALSPS_CONTROL  (LEDCURRENT_100MA | ALSGAIN_X2X2)
#define PS_ALS_SET_ALSPS_ALS_64X  (LEDCURRENT_100MA | ALSGAIN_X64X64)
#define PS_ALS_SET_INTR_PERSIST   (PSGAIN_X2 | 0x1)

#define PS_ALS_INTR_A              (PS_THH_BOTH_OUTSIDE | POLA_ACTIVEL)
#define PS_ALS_INTR_B              (OUTPUT_LATCH | MODE_PROXIMITY)
#define PS_ALS_SET_INTR            (PS_ALS_INTR_A | PS_ALS_INTR_B)
#define PS_ALS_SET_ALS_TH          (2000)
#define PS_ALS_SET_ALS_TL          (0x0000)
#define PS_ALS_SET_MIN_DELAY_TIME  (100)
/* POWER SUPPLY VOLTAGE RANGE */
#define RPR0521C_VDD_MIN_UV  (2000000)
#define RPR0521C_VDD_MAX_UV  (3300000)
#define RPR0521C_VIO_MIN_UV  (1750000)
#define RPR0521C_VIO_MAX_UV  (1950000)

/* OTHER */
#ifdef _ALS_BIG_ENDIAN_
#define CONVERT_TO_BE(value)
    ((((value) >> 8) & 0xFF) | (((value) << 8) & 0xFF00))
#else
#define CONVERT_TO_BE(value) (value)
#endif

#define _FUNCTION_USED_ (0)

/*************** Structs ******************/
struct  wake_lock ps_lock;
struct ALS_PS_DATA {
    struct i2c_client *client;
    struct regulator *vdd;
    struct regulator *vio;
    struct mutex update_lock;
    struct delayed_work dwork;  /* for PS interrupt */
    struct delayed_work    als_dwork; /* for ALS polling */
    struct input_dev *input_dev_als;
    struct input_dev *input_dev_ps;

    struct sensors_classdev als_cdev;
    struct sensors_classdev ps_cdev;
/*
    struct work_struct tmd_work;
    struct workqueue_struct *tmd_wq;
    int int_gpio;
    int irq;
*/
    unsigned int enable;
    unsigned int als_time;
    unsigned int ps_time;
    unsigned int ps_th_l;
    unsigned int ps_th_h;
    unsigned int ps_th_l_back;
    unsigned int ps_th_h_back;
    unsigned int ps_3cm_delta; // PS raw 3cm_delta
    unsigned int ps_5cm_delta; // PS raw 5cm_delta
    unsigned int power_on_max_ct; // Max of power on calibration crosstalk, if exceeded, invalid power-on calibration

    unsigned int als_th_l;
    unsigned int als_th_h;
    unsigned int persistence;
    unsigned int control;
    unsigned int irq_gpio;
    unsigned int irq_gpio_flags;

    /* register value */
    unsigned short als_data0_raw;
    unsigned short als_data1_raw;
    unsigned short ps_data_raw;

    /* control flag from HAL */
    unsigned int enable_ps_sensor;
    unsigned int enable_als_sensor;

    unsigned int ps_suspend_flag;
    unsigned int als_suspend_flag;

    /* PS parameters */
    unsigned int ps_direction;    /* 0 = near-to-far; 1 = far-to-near */
    unsigned int ps_data;     /* to store PS data */
    float ps_distance;
    unsigned int ledcurrent;

    /* ALS parameters */
    unsigned int als_data;      /* to store ALS data */
    unsigned int last_als_data; /* to store ALS data */
    unsigned int als_level;
    unsigned int gain0;
    unsigned int gain1;
    unsigned int als_poll_delay;

    unsigned int type;
	
    /*PS calibration*/
    unsigned int ps_factory_ct;
    unsigned int ps_cal_cross_talk;	/* cross_talk value */
    unsigned int ps_cal_result;		/* result of calibration*/
    char calibrate_buf[CAL_NUM];
    int ps_cal_params[3];
};

typedef struct CALC_DATA {
        long long      data;
        long long      data0;
        long long      data1;
        unsigned char  gain_data0;
        unsigned char  gain_data1;
        unsigned long  dev_unit;
        unsigned short als_time;
        unsigned short als_data0;
        unsigned short als_data1;
}calc_data_type;

typedef struct CALC_ANS {
        unsigned long positive;
        unsigned long decimal;
}calc_ans_type;

typedef enum
{
	PS_CAL_FACTORY = 20, // ps calibrate in factory mode, absolutely no shelter
	PS_CAL_STARTUP, // ps start up calibration
	PS_CAL_CALL, // ps call calibration, not used on Qualcom platform
} PS_CAL_TYPE;

#endif
