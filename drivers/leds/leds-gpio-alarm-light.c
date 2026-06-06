/*
 * LEDs driver for GPIOs
 *
 * Copyright (C) 2007 8D Technologies inc.
 * Raphael Assenat <raph@8d.com>
 * Copyright (C) 2008 Freescale Semiconductor, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 */
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/platform_device.h>
#include <linux/gpio.h>
#include <linux/leds.h>
#include <linux/of_platform.h>
#include <linux/of_gpio.h>
#include <linux/slab.h>
#include <linux/workqueue.h>
#include <linux/module.h>
#include <linux/pinctrl/consumer.h>
#include <linux/err.h>
#include <soc/qcom/sysmon.h>
#include <linux/sched.h>

#define FLASHLIGHT_CTRL_MODEM

struct gpio_led_data {
	struct led_classdev cdev;
	unsigned gpio;
	struct work_struct work;
	u8 new_level;
	u8 can_sleep;
	u8 active_low;
	u8 blinking;
	int (*platform_gpio_blink_set)(unsigned gpio, int state,
			unsigned long *delay_on, unsigned long *delay_off);
};

enum {
	BLINK_MODE_OFF = 0,
	BLINK_MODE_LEFT_RIGHT_ON_ALTERNATIVE = 1,
	BLINK_MODE_LEFT_RIGHT_ON_SIMULANEOUSLY = 2,
};

#define LCD_BLINK_CMD_BUFFER_SZIE 50
static char leds_blink_cmd[LCD_BLINK_CMD_BUFFER_SZIE];

static int blink_time_peroid_ms = 500;
static int left_right_blink_on_simulaneously = 0;
static int blinking = 0;

#ifndef FLASHLIGHT_CTRL_MODEM
static int blinking_is_left_on = 0;
struct delayed_work blink_dwork;
#else
enum {
	RIGHT_ON,
	RIGHT_OFF,
	LEFT_ON,
	LEFT_OFF,
	BLINK_ON,
	BLINK_OFF,
};

static char* led_cmd[] = {
	[RIGHT_ON]			= "flashrighton",
	[RIGHT_OFF]			= "flashrightoff",
	[LEFT_ON]		= "flashlefton",
	[LEFT_OFF]		= "flashleftoff",
	[BLINK_ON]			= "flashblinkon",
	[BLINK_OFF]			= "flashblinkoff",
};
#endif

static struct gpio_led_data *right_light = NULL;
static struct gpio_led_data *left_light = NULL;

static struct mutex leds_mutex;

#ifdef FLASHLIGHT_CTRL_MODEM
static void alarm_light_start_blinking(void)
{
	mutex_lock(&leds_mutex);	
	snprintf(leds_blink_cmd, LCD_BLINK_CMD_BUFFER_SZIE, "%s:%d:%d", led_cmd[BLINK_ON], left_right_blink_on_simulaneously, blink_time_peroid_ms);
	sysmon_send_led_cmd(SYSMON_SS_MODEM, leds_blink_cmd);
	mutex_unlock(&leds_mutex);
}

static void alarm_light_stop_blinking(void)
{
	mutex_lock(&leds_mutex);	
	snprintf(leds_blink_cmd, LCD_BLINK_CMD_BUFFER_SZIE, "%s:%d:%d", led_cmd[BLINK_OFF], left_right_blink_on_simulaneously, blink_time_peroid_ms);
	sysmon_send_led_cmd(SYSMON_SS_MODEM, leds_blink_cmd);
	if(right_light->cdev.brightness) {
		gpio_set_value(right_light->gpio, 1);
	} else {
		gpio_set_value(right_light->gpio, 0);
	}
	if(left_light->cdev.brightness) {
		gpio_set_value(left_light->gpio, 1);
	} else {
		gpio_set_value(left_light->gpio, 0);
	}
	mutex_unlock(&leds_mutex);

}
#else
static void alarm_light_blink_callback(struct work_struct *work)
{
	mutex_lock(&leds_mutex);	
	if(blinking_is_left_on) {
		if(left_right_blink_on_simulaneously) {
			gpio_set_value(right_light->gpio, 0);
			gpio_set_value(left_light->gpio, 0);
		} else {
			gpio_set_value(right_light->gpio, 1);
			gpio_set_value(left_light->gpio, 0);
		}
		blinking_is_left_on = 0;
	} else {
		if(left_right_blink_on_simulaneously) {
			gpio_set_value(right_light->gpio, 1);
			gpio_set_value(left_light->gpio, 1);
		} else {
			gpio_set_value(right_light->gpio, 0);
			gpio_set_value(left_light->gpio, 1);
		}
		blinking_is_left_on = 1;
	}
	mutex_unlock(&leds_mutex);
	schedule_delayed_work(&blink_dwork, msecs_to_jiffies(blink_time_peroid_ms));
}

static void alarm_light_start_blinking(void)
{
	cancel_delayed_work_sync(&blink_dwork);
	mutex_lock(&leds_mutex);	
	blinking_is_left_on = 0;
	if(left_right_blink_on_simulaneously) {
		gpio_set_value(right_light->gpio, 0);
		gpio_set_value(left_light->gpio, 0);
	} else {
		gpio_set_value(right_light->gpio, 1);
		gpio_set_value(left_light->gpio, 0);
	}
	mutex_unlock(&leds_mutex);
	schedule_delayed_work(&blink_dwork, msecs_to_jiffies(blink_time_peroid_ms));
}

static void alarm_light_stop_blinking(void)
{
	blinking_is_left_on = 0;
	cancel_delayed_work_sync(&blink_dwork);
	mutex_lock(&leds_mutex);	
	if(right_light->cdev.brightness) {
		gpio_set_value(right_light->gpio, 1);
	} else {
		gpio_set_value(right_light->gpio, 0);
	}
	if(left_light->cdev.brightness) {
		gpio_set_value(left_light->gpio, 1);
	} else {
		gpio_set_value(left_light->gpio, 0);
	}
	mutex_unlock(&leds_mutex);

}
#endif

static void gpio_led_set(struct led_classdev *led_cdev,
	enum led_brightness value)
{
	struct gpio_led_data *led_dat =
		container_of(led_cdev, struct gpio_led_data, cdev);
	int level;
	int led_cmd_type = 0;

	if (value == LED_OFF)
		level = 0;
	else
		level = 1;

	if (led_dat->active_low)
		level = !level;

	/* Setting GPIOs with I2C/etc requires a task context, and we don't
	 * seem to have a reliable way to know if we're already in one; so
	 * let's just assume the worst.
	 */
	mutex_lock(&leds_mutex);	
	gpio_set_value(led_dat->gpio, level);
	#ifdef FLASHLIGHT_CTRL_MODEM
	if(!strcmp((led_dat->cdev).name, "right")) {
		if(level)
			led_cmd_type = RIGHT_ON;
		else
			led_cmd_type = RIGHT_OFF;
	} else {
		if(level)
			led_cmd_type = LEFT_ON;
		else
			led_cmd_type = LEFT_OFF;
	}
		
	snprintf(leds_blink_cmd, LCD_BLINK_CMD_BUFFER_SZIE, "%s", led_cmd[led_cmd_type]);
	sysmon_send_led_cmd(SYSMON_SS_MODEM, leds_blink_cmd);
	#endif
	mutex_unlock(&leds_mutex);
}

static ssize_t led_blink_solid_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", blinking);
}

static ssize_t led_blink_solid_store(struct device *dev,
		struct device_attribute *attr,
		const char *buf, size_t size)
{
	struct led_classdev *led_cdev = dev_get_drvdata(dev);
	struct gpio_led_data *led_dat =
		container_of(led_cdev, struct gpio_led_data, cdev);
	long blink;
	int err;

	err = kstrtol(buf, 10, &blink);
	if (!err) {
		led_dat->blinking = blink;
	}

	if(blink == BLINK_MODE_LEFT_RIGHT_ON_ALTERNATIVE)
		left_right_blink_on_simulaneously = 0;
	else if(blink >= BLINK_MODE_LEFT_RIGHT_ON_SIMULANEOUSLY)
		left_right_blink_on_simulaneously = 1;
	
	if(blink) {
		alarm_light_start_blinking();
		blinking = 1;
	} else {
		alarm_light_stop_blinking();
		blinking = 0;
	}
	return size;
}

static DEVICE_ATTR(blink, 0644, led_blink_solid_show, led_blink_solid_store);


static ssize_t led_blink_peroid_show(struct device *dev,
		struct device_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", blink_time_peroid_ms);
}

static ssize_t led_blink_peroid_store(struct device *dev,
		struct device_attribute *attr,
		const char *buf, size_t size)
{
	long peroid;
	int err = kstrtol(buf, 10, &peroid);
	if (!err) {
		blink_time_peroid_ms = peroid;
	}

	pr_info("alarm_light(%s) blink_time_peroid_ms = %d\n", current->comm, blink_time_peroid_ms);
	
	return size;
}

static DEVICE_ATTR(blink_peroid, 0644, led_blink_peroid_show, led_blink_peroid_store);

static int create_gpio_led(const struct gpio_led *template,
	struct gpio_led_data *led_dat, struct device *parent,
	int (*blink_set)(unsigned, int, unsigned long *, unsigned long *))
{
	int ret, state;

	led_dat->gpio = -1;

	/* skip leds that aren't available */
	if (!gpio_is_valid(template->gpio)) {
		dev_info(parent, "Skipping unavailable LED gpio %d (%s)\n",
				template->gpio, template->name);
		return 0;
	}

	ret = devm_gpio_request(parent, template->gpio, template->name);
	if (ret < 0)
		return ret;

	led_dat->cdev.name = template->name;
	led_dat->cdev.default_trigger = template->default_trigger;
	led_dat->gpio = template->gpio;
	led_dat->can_sleep = gpio_cansleep(template->gpio);
	led_dat->active_low = template->active_low;
	led_dat->blinking = 0;
	//if (blink_set) {
	//	led_dat->platform_gpio_blink_set = blink_set;
	//	led_dat->cdev.blink_set = gpio_blink_set;
	//}
	led_dat->cdev.brightness_set = gpio_led_set;
	if (template->default_state == LEDS_GPIO_DEFSTATE_KEEP)
		state = !!gpio_get_value_cansleep(led_dat->gpio) ^ led_dat->active_low;
	else
		state = (template->default_state == LEDS_GPIO_DEFSTATE_ON);
	led_dat->cdev.brightness = state ? LED_FULL : LED_OFF;
	if (!template->retain_state_suspended)
		led_dat->cdev.flags |= LED_CORE_SUSPENDRESUME;

	ret = gpio_direction_output(led_dat->gpio, led_dat->active_low ^ state);
	if (ret < 0)
		return ret;

	//INIT_WORK(&led_dat->work, gpio_led_work);

	ret = led_classdev_register(parent, &led_dat->cdev);
	if (ret < 0)
		return ret;

	if ((!strcmp(led_dat->cdev.name, "right") ||!strcmp(led_dat->cdev.name, "left"))) {
		ret = device_create_file(led_dat->cdev.dev, &dev_attr_blink);
		if (ret) {
			pr_err("leds %s: create dev_attr_blink failed\n", led_dat->cdev.name);
			return ret;
		}
		ret = device_create_file(led_dat->cdev.dev, &dev_attr_blink_peroid);
		if (ret) {
			pr_err("leds %s: create dev_attr_blink_peroid failed\n", led_dat->cdev.name);
			return ret;
		}
		/*
		ret = device_create_file(led_dat->cdev.dev, &dev_attr_blink_on);
		if (ret) {
			pr_err("leds %s: create dev_attr_blink_on failed\n", led_dat->cdev.name);
			return ret;
		}
		ret = device_create_file(led_dat->cdev.dev, &dev_attr_blink_off);
		if (ret) {
			pr_err("leds %s: create dev_attr_blink_off failed\n", led_dat->cdev.name);
			return ret;
		}
		*/
		if(!strcmp(led_dat->cdev.name, "right"))
			right_light = led_dat;
		else if(!strcmp(led_dat->cdev.name, "left"))
			left_light = led_dat;
	}


	return 0;
}

static void delete_gpio_led(struct gpio_led_data *led)
{
	if (!gpio_is_valid(led->gpio))
		return;
	led_classdev_unregister(&led->cdev);
	cancel_work_sync(&led->work);
}

struct gpio_leds_priv {
	int num_leds;
	struct gpio_led_data leds[];
};

static inline int sizeof_gpio_leds_priv(int num_leds)
{
	return sizeof(struct gpio_leds_priv) +
		(sizeof(struct gpio_led_data) * num_leds);
}

/* Code to create from OpenFirmware platform devices */
#ifdef CONFIG_OF_GPIO
static struct gpio_leds_priv *gpio_leds_create_of(struct platform_device *pdev)
{
	struct device_node *np = pdev->dev.of_node, *child;
	struct gpio_leds_priv *priv;
	int count, ret;

	/* count LEDs in this device, so we know how much to allocate */
	count = of_get_child_count(np);
	if (!count)
		return ERR_PTR(-ENODEV);

	for_each_child_of_node(np, child)
		if (of_get_gpio(child, 0) == -EPROBE_DEFER)
			return ERR_PTR(-EPROBE_DEFER);

	priv = devm_kzalloc(&pdev->dev, sizeof_gpio_leds_priv(count),
			GFP_KERNEL);
	if (!priv)
		return ERR_PTR(-ENOMEM);

	for_each_child_of_node(np, child) {
		struct gpio_led led = {};
		enum of_gpio_flags flags;
		const char *state;

		led.gpio = of_get_gpio_flags(child, 0, &flags);
		led.active_low = flags & OF_GPIO_ACTIVE_LOW;
		led.name = of_get_property(child, "label", NULL) ? : child->name;
		led.default_trigger =
			of_get_property(child, "linux,default-trigger", NULL);
		state = of_get_property(child, "default-state", NULL);
		if (state) {
			if (!strcmp(state, "keep"))
				led.default_state = LEDS_GPIO_DEFSTATE_KEEP;
			else if (!strcmp(state, "on"))
				led.default_state = LEDS_GPIO_DEFSTATE_ON;
			else
				led.default_state = LEDS_GPIO_DEFSTATE_OFF;
		}

		led.retain_state_suspended =
			(unsigned)of_property_read_bool(child,
				"retain-state-suspended");

		ret = create_gpio_led(&led, &priv->leds[priv->num_leds++],
				      &pdev->dev, NULL);
		if (ret < 0) {
			of_node_put(child);
			goto err;
		}
	}

	return priv;

err:
	for (count = priv->num_leds - 2; count >= 0; count--)
		delete_gpio_led(&priv->leds[count]);
	return ERR_PTR(-ENODEV);
}

static const struct of_device_id of_gpio_leds_match[] = {
	{.compatible = "gpio-alarm-light",},
	{},
};
#else /* CONFIG_OF_GPIO */
static struct gpio_leds_priv *gpio_leds_create_of(struct platform_device *pdev)
{
	return ERR_PTR(-ENODEV);
}
#endif /* CONFIG_OF_GPIO */


static int gpio_led_probe(struct platform_device *pdev)
{
	struct gpio_led_platform_data *pdata = pdev->dev.platform_data;
	struct gpio_leds_priv *priv;
	struct pinctrl *pinctrl;
	int i, ret = 0;

	pr_info("%s: %s\n", __FILE__, __func__);

	pinctrl = devm_pinctrl_get_select_default(&pdev->dev);
	if (IS_ERR(pinctrl))
		dev_warn(&pdev->dev,
			"pins are not configured from the driver\n");


	mutex_init(&leds_mutex);

	if (pdata && pdata->num_leds) {
		priv = devm_kzalloc(&pdev->dev,
				sizeof_gpio_leds_priv(pdata->num_leds),
					GFP_KERNEL);
		if (!priv)
			return -ENOMEM;

		priv->num_leds = pdata->num_leds;
		for (i = 0; i < priv->num_leds; i++) {
			ret = create_gpio_led(&pdata->leds[i],
					      &priv->leds[i],
					      &pdev->dev, pdata->gpio_blink_set);
			if (ret < 0) {
				/* On failure: unwind the led creations */
				for (i = i - 1; i >= 0; i--)
					delete_gpio_led(&priv->leds[i]);
				return ret;
			}
		}
	} else {
		priv = gpio_leds_create_of(pdev);
		if (IS_ERR(priv))
			return PTR_ERR(priv);
	}

	platform_set_drvdata(pdev, priv);

	#ifndef FLASHLIGHT_CTRL_MODEM
	INIT_DELAYED_WORK(&blink_dwork, alarm_light_blink_callback);
	#endif

	return 0;
}

static int gpio_led_remove(struct platform_device *pdev)
{
	struct gpio_leds_priv *priv = platform_get_drvdata(pdev);
	int i;

	for (i = 0; i < priv->num_leds; i++)
		delete_gpio_led(&priv->leds[i]);

	platform_set_drvdata(pdev, NULL);

	return 0;
}

static struct platform_driver gpio_led_driver = {
	.probe		= gpio_led_probe,
	.remove		= gpio_led_remove,
	.driver		= {
		.name	= "gpio-alarm-light",
		.owner	= THIS_MODULE,
		.of_match_table = of_match_ptr(of_gpio_leds_match),
	},
};

module_platform_driver(gpio_led_driver);

MODULE_AUTHOR("Raphael Assenat <raph@8d.com>, Trent Piepho <tpiepho@freescale.com>");
MODULE_DESCRIPTION("GPIO LED driver");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:leds-gpio");

