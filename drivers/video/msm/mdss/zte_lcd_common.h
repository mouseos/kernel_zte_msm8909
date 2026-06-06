#ifndef ZTE_LCD_COMMON_H
#define ZTE_LCD_COMMON_H

#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/module.h>
#include <linux/interrupt.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/delay.h>
#include <linux/slab.h>
#include <linux/leds.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/time.h>
#include <linux/spinlock.h>
#include <linux/semaphore.h>
#include <linux/err.h>
#include <linux/uaccess.h>
#include <linux/ctype.h>
#include <linux/debugfs.h>
#include <linux/sysfs.h>
#include <linux/proc_fs.h>
#include <linux/spi/spi.h>

#define ZTE_LCD_COVERT_BACKLEVEL
#define ZTE_GET_BOOT_MODE
#define ZTE_LCD_DEBUG


enum {
    BOOT_MODE_FTM               = 0,
    BOOT_MODE_RECOVERY,
    BOOT_MODE_FASTBOOT,
    BOOT_MODE_LCD_CYCLE_TEST,
    BOOT_MODE_CHARGER,
    BOOT_MODE_NORMAL,
    BOOT_MODE_FFBM,
    BOOT_MODE_UNKNOWN
};

struct zte_lcd_ctrl_data{
       // char lcd_bl_register_len;

        //char lcd_tp_binding_reset;
        //char lcd_resethigh_insleep;
        #ifdef CONFIG_ZTE_LCD_GPIO_CTRL_POWER
	#ifdef  CONFIG_ZTE_LCD_SSD1306B
        int lcd_12v_sw;
	 int lcd_12v_dcdc;
	int (*gpio_enable_ssd1305_12v_power) (int enable);
	#endif
        int disp_iovdd_en_gpio;
        int (*gpio_enable_lcd_power) (int enable);
        #endif

        #ifdef CONFIG_ZTE_LCD_BACKLEVEL_CURVE
        int (*zte_covert_brightness) (int level,u32 bl_max);
        #endif
        char lcd_panel_name[60];
	#ifdef  CONFIG_ZTE_LCD_SPI_RECOVERY
	char *kickoff_recovery_buff;
	struct delayed_work lcd_recovery_work;
	#endif
};

struct zte_lcd_reg_debug{
	bool is_read_mode;// 1 read ,0 write
	//bool is_hs_mode;   // 1 hs mode, 0 lp mode
	//char dtype;
	unsigned char length;
	char rbuf[32];
	char wbuf[32];
	char reserved[16];
};

#define ZTE_LCD_LOG(fmt, args...) 				printk("[MSM_LCD]" fmt, ## args)

#endif
