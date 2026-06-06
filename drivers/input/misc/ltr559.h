#ifndef	__LTR559_H__
#define	__LTR559_H__

#define DRIVER_VERSION		"1.13"
#define DEVICE_NAME		"ltr559ALSPS"

#define PARTID				0x92
#define MANUID				0x05

#define RATIO_HYSVAL		2//10

#define DEFAULT_CROSS_TALK		100
#define ADD_TO_CROSS_TALK			300
#define SUB_FROM_PS_THRESHOLD	100

#define PS_MAX_INIT_KEPT_DATA_COUNTER		8
#define PS_MAX_MOV_AVG_KEPT_DATA_CTR		7

/* LTR-559 Registers */
#define ltr559_ALS_CONTR		0x80
#define ltr559_PS_CONTR			0x81
#define ltr559_PS_LED			0x82
#define ltr559_PS_N_PULSES		0x83
#define ltr559_PS_MEAS_RATE		0x84
#define ltr559_ALS_MEAS_RATE	0x85
#define ltr559_PART_ID			0x86
#define ltr559_MANUFACTURER_ID	0x87
#define ltr559_ALS_DATA_CH1_0	0x88
#define ltr559_ALS_DATA_CH1_1	0x89
#define ltr559_ALS_DATA_CH0_0	0x8A
#define ltr559_ALS_DATA_CH0_1	0x8B
#define ltr559_ALS_PS_STATUS	0x8C
#define ltr559_PS_DATA_0			0x8D
#define ltr559_PS_DATA_1			0x8E
#define ltr559_INTERRUPT		0x8F
#define ltr559_PS_THRES_UP_0	0x90
#define ltr559_PS_THRES_UP_1	0x91
#define ltr559_PS_THRES_LOW_0	0x92
#define ltr559_PS_THRES_LOW_1	0x93
#define ltr559_PS_OFFSET_1		0x94
#define ltr559_PS_OFFSET_0		0x95
#define ltr559_ALS_THRES_UP_0	0x97
#define ltr559_ALS_THRES_UP_1	0x98
#define ltr559_ALS_THRES_LOW_0	0x99
#define ltr559_ALS_THRES_LOW_1	0x9A
#define ltr559_INTERRUPT_PRST	0x9E

/* address 0x80 */
#define ALS_MODE_ACTIVE	(1 << 0)
#define ALS_MODE_STDBY		(0 << 0)
#define ALS_SW_RESET		(1 << 1)
#define ALS_SW_NRESET		(0 << 1)
#define ALS_GAIN_1x			(0 << 2)
#define ALS_GAIN_2x			(1 << 2)
#define ALS_GAIN_4x			(2 << 2)
#define ALS_GAIN_8x			(3 << 2)
#define ALS_GAIN_48x		(6 << 2)
#define ALS_GAIN_96x		(7 << 2)
#define ALS_MODE_RDBCK		0
#define ALS_SWRT_RDBCK		1
#define ALS_GAIN_RDBCK			2
#define ALS_CONTR_RDBCK		3

/* address 0x81 */
#define PS_MODE_ACTIVE		(3 << 0)
#define PS_MODE_STDBY		(0 << 0)
#define PS_GAIN_16x			(0 << 2)
#define PS_GAIN_32x			(2 << 2)
#define PS_GAIN_64x			(3 << 2)
#define PS_SATUR_INDIC_EN	(1 << 5)
#define PS_SATU_INDIC_DIS	(0 << 5)
#define PS_MODE_RDBCK			0
#define PS_GAIN_RDBCK			1
#define PS_SATUR_RDBCK			2
#define PS_CONTR_RDBCK		3

/* address 0x82 */
#define LED_CURR_5MA			(0 << 0)
#define LED_CURR_10MA			(1 << 0)
#define LED_CURR_20MA			(2 << 0)
#define LED_CURR_50MA			(3 << 0)
#define LED_CURR_100MA			(4 << 0)
#define LED_CURR_DUTY_25PC	(0 << 3)
#define LED_CURR_DUTY_50PC	(1 << 3)
#define LED_CURR_DUTY_75PC	(2 << 3)
#define LED_CURR_DUTY_100PC	(3 << 3)
#define LED_PUL_FREQ_30KHZ		(0 << 5)
#define LED_PUL_FREQ_40KHZ		(1 << 5)
#define LED_PUL_FREQ_50KHZ		(2 << 5)
#define LED_PUL_FREQ_60KHZ		(3 << 5)
#define LED_PUL_FREQ_70KHZ		(4 << 5)
#define LED_PUL_FREQ_80KHZ		(5 << 5)
#define LED_PUL_FREQ_90KHZ		(6 << 5)
#define LED_PUL_FREQ_100KHZ	(7 << 5)
#define LED_CURR_RDBCK				0
#define LED_CURR_DUTY_RDBCK		1
#define LED_PUL_FREQ_RDBCK		2
#define PS_LED_RDBCK				3

/* address 0x84 */
#define PS_MEAS_RPT_RATE_50MS		(0 << 0)
#define PS_MEAS_RPT_RATE_70MS		(1 << 0)
#define PS_MEAS_RPT_RATE_100MS	(2 << 0)
#define PS_MEAS_RPT_RATE_200MS	(3 << 0)
#define PS_MEAS_RPT_RATE_500MS	(4 << 0)
#define PS_MEAS_RPT_RATE_1000MS	(5 << 0)
#define PS_MEAS_RPT_RATE_2000MS	(6 << 0)
#define PS_MEAS_RPT_RATE_10MS		(8 << 0)

/* address 0x85 */
#define ALS_MEAS_RPT_RATE_50MS	(0 << 0)
#define ALS_MEAS_RPT_RATE_100MS	(1 << 0)
#define ALS_MEAS_RPT_RATE_200MS	(2 << 0)
#define ALS_MEAS_RPT_RATE_500MS	(3 << 0)
#define ALS_MEAS_RPT_RATE_1000MS	(4 << 0)
#define ALS_MEAS_RPT_RATE_2000MS	(5 << 0)
#define ALS_INTEG_TM_100MS			(0 << 3)
#define ALS_INTEG_TM_50MS			(1 << 3)
#define ALS_INTEG_TM_200MS			(2 << 3)
#define ALS_INTEG_TM_400MS			(3 << 3)
#define ALS_INTEG_TM_150MS			(4 << 3)
#define ALS_INTEG_TM_250MS			(5 << 3)
#define ALS_INTEG_TM_300MS			(6 << 3)
#define ALS_INTEG_TM_350MS			(7 << 3)
#define ALS_MEAS_RPT_RATE_RDBCK		0
#define ALS_INTEG_TM_RDBCK			1
#define ALS_MEAS_RATE_RDBCK			2

/* address 0x86 */
#define PART_NUM_ID_RDBCK		0
#define REVISION_ID_RDBCK		1
#define PART_ID_REG_RDBCK		2

/* address 0x8C */
#define PS_DATA_STATUS_RDBCK		0
#define PS_INTERR_STATUS_RDBCK	1
#define ALS_DATA_STATUS_RDBCK		2
#define ALS_INTERR_STATUS_RDBCK	3
#define ALS_GAIN_STATUS_RDBCK		4
#define ALS_VALID_STATUS_RDBCK	5
#define ALS_PS_STATUS_RDBCK		6

/* address 0x8F */
#define INT_MODE_00			(0 << 0)
#define INT_MODE_PS_TRIG		(1 << 0)
#define INT_MODE_ALS_TRIG		(2 << 0)
#define INT_MODE_ALSPS_TRIG	(3 << 0)
#define INT_POLAR_ACT_LO		(0 << 2)
#define INT_POLAR_ACT_HI		(1 << 2)
#define INT_MODE_RDBCK			0
#define INT_POLAR_RDBCK			1
#define INT_INTERRUPT_RDBCK		2

/* address 0x9E */
#define ALS_PERSIST_SHIFT	0
#define PS_PERSIST_SHIFT	4
#define ALS_PRST_RDBCK		0
#define PS_PRST_RDBCK		1
#define ALSPS_PRST_RDBCK	2

#define SET_BIT		1
#define CLR_BIT		0

#define ALS			0
#define PS			1
#define ALSPS		2
//#define PS_W_SATURATION_BIT	3

#define PON_DELAY		600

#define ALS_MIN_MEASURE_VAL		0
#define ALS_MAX_MEASURE_VAL		65535
#define ALS_VALID_MEASURE_MASK	ALS_MAX_MEASURE_VAL

#define PS_MIN_MEASURE_VAL		0
#define PS_MAX_MEASURE_VAL		2047
#define PS_VALID_MEASURE_MASK		PS_MAX_MEASURE_VAL

#define LO_LIMIT					0
#define HI_LIMIT					1
#define LO_N_HI_LIMIT			2

#define PS_OFFSET_MIN_VAL		0
#define PS_OFFSET_MAX_VAL		1023

#define FAR_VAL					1
#define NEAR_VAL				0

#define I2C_RETRY 5

/* POWER SUPPLY VOLTAGE RANGE */
#define ltr559_VDD_MIN_UV	2000000
#define ltr559_VDD_MAX_UV	3300000
#define ltr559_VIO_MIN_UV	1750000
#define ltr559_VIO_MAX_UV	1950000

/* IOCTLs for ltr559 device */
#define ltr559_IOCTL_MAGIC				'c'
#define ltr559_IOCTL_PS_ENABLE			_IOR(ltr559_IOCTL_MAGIC, 1, int *)
#define ltr559_IOCTL_PS_GET_ENABLED	_IOW(ltr559_IOCTL_MAGIC, 2, int *)
#define ltr559_IOCTL_ALS_ENABLE			_IOR(ltr559_IOCTL_MAGIC, 3, int *)
#define ltr559_IOCTL_ALS_GET_ENABLED	_IOW(ltr559_IOCTL_MAGIC, 4, int *)

/* PS CAL */
#define PS_CAL_NUM				5
#define LTR_CAL_SKIP_COUNT		5
#define LTR_MAX_CAL			(10 + LTR_CAL_SKIP_COUNT)
#define CAL_NUM					99
#define MAX_NUM_PS_DATA1		PS_MAX_MOV_AVG_KEPT_DATA_CTR
#define STARTING_PS_INDEX1		0
#define ENDING_PS_INDEX1		5
#define NUM_AVG_DATA1			5
#define MAX_NUM_PS_DATA2		PS_MAX_INIT_KEPT_DATA_COUNTER
#define STARTING_PS_INDEX2		3
#define NUM_AVG_DATA2			3

/*(Linux RTOS)>*/
struct ltr559_platform_data {
	/* ALS */
	uint16_t pfd_levels[5];
	uint16_t pfd_als_lowthresh;
	uint16_t pfd_als_highthresh;
	int pfd_disable_als_on_suspend;

	/* PS */
	uint16_t pfd_ps_lowthresh_def; // default low-threshold without any ps calibration
	uint16_t pfd_ps_highthresh_def; // default high-threshold without any ps calibration
	uint16_t ps_3cm_delta; // PS raw 3cm_delta
	uint16_t ps_5cm_delta; // PS raw 5cm_delta
	uint16_t power_on_cal_max_diff; // Max diff between power on calibration crosstalk and factory value, if exceeded, invalid power-on calibration
	uint16_t call_cal_max_diff; // Max diff between call calibration crosstalk and now-used value, if exceeded, invalid ps call calibration	
	uint16_t power_on_max_ct; // Max of power on calibration crosstalk, if exceeded, invalid power-on calibration
	int pfd_disable_ps_on_suspend;
	unsigned int cross_talk;

	/* Interrupt */
	int pfd_gpio_int_no;

	int (*init)(void);
	void (*exit)(void);
	int (*power_on)(bool);
};

struct ltr559_data {
	/* Device */
	struct i2c_client *i2c_client;
	struct input_dev *als_input_dev;
	struct input_dev *ps_input_dev;
	struct workqueue_struct *workqueue;
	struct delayed_work als_dwork; 
	struct sensors_classdev als_cdev;
	struct sensors_classdev ps_cdev;
	struct ltr559_platform_data *platform_data;

	/* regulator data */
	bool power_on;
	struct regulator *vdd;
	struct regulator *vio;

	/* ALS */
	unsigned int enable_als_sensor;
	uint8_t als_irq_flag;
	uint16_t als_lowthresh;
	uint16_t als_highthresh;
	uint16_t default_als_lowthresh;
	uint16_t default_als_highthresh;
	uint16_t *adc_levels;
	uint8_t disable_als_on_suspend; /* Flag to suspend ALS on suspend or not */
	unsigned int als_poll_delay; 

	/* PS */
	struct mutex ps_cal_mutex;
	unsigned int enable_ps_sensor;
	uint8_t ps_irq_flag;
	uint16_t ps_lowthresh;
	uint16_t ps_highthresh;
	uint16_t default_ps_lowthresh;
	uint16_t default_ps_highthresh;
	uint16_t ps_3cm_delta; // PS raw 3cm_delta
	uint16_t ps_5cm_delta; // PS raw 5cm_delta
	uint16_t power_on_cal_max_diff; // Max diff between power on calibration crosstalk and factory value, if exceeded, invalid power-on calibration
	uint16_t call_cal_max_diff; // Max diff between call calibration crosstalk and now-used value, if exceeded, invalid ps call calibration	
	uint16_t power_on_max_ct; // Max of power on calibration crosstalk, if exceeded, invalid power-on calibration
	/* Flag to suspend PS on suspend or not */
	uint8_t disable_ps_on_suspend;

	/*PS calibration*/
	unsigned int ps_factory_ct;
	unsigned int ps_cal_cross_talk;	/* cross_talk value */
	unsigned int ps_cal_result;		/* result of calibration*/
	char calibrate_buf[CAL_NUM];
	int ps_cal_params[3];

	/* LED */
	int led_pulse_freq;
	int led_duty_cyc;
	int led_peak_curr;
	int led_pulse_count;

	/* Interrupt */
	int irq;
	int gpio_int_no;
	int is_suspend;
};

typedef enum
{
	PS_CAL_FACTORY = 20, // ps calibrate in factory mode, absolutely no shelter
	PS_CAL_STARTUP, // ps start up calibration
	PS_CAL_CALL, // ps call calibration, not used on Qualcom platform
} PS_CAL_TYPE;

#endif
