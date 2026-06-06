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
#include <linux/clk.h>
#include <linux/wakelock.h>


static int gpio_en = -1;
static int buzzer_enable = 0;
static struct clk *buzzer_clk = NULL;
static int clk_freq_curr = 0;
static int peroid_ms = -1;
static int initialized = 0;
static int buzzer_enabled = 0;
enum {
	CLK_FREQ_LOW = 7400,
	CLK_FREQ_HI = 8400,
};

struct delayed_work dwork;
static struct mutex mutex;

struct wake_lock buzzer_wklock;

static void zte_buzzer_callback(struct work_struct *work)
{
	mutex_lock(&mutex);
	if (clk_freq_curr == CLK_FREQ_LOW) {
		clk_set_rate(buzzer_clk, CLK_FREQ_HI);
		clk_freq_curr = CLK_FREQ_HI;
	} else {
		clk_set_rate(buzzer_clk, CLK_FREQ_LOW);
		clk_freq_curr = CLK_FREQ_LOW;
	}
	mutex_unlock(&mutex);
	schedule_delayed_work(&dwork, msecs_to_jiffies(peroid_ms));
}

static void zte_buzzer_enable(void)
{
	if (initialized == 0)
		return;

	cancel_delayed_work_sync(&dwork);
	mutex_lock(&mutex);
	if (buzzer_enabled == 0) {
		gpio_set_value(gpio_en, 1);
		clk_freq_curr = CLK_FREQ_LOW;
		clk_set_rate(buzzer_clk, CLK_FREQ_LOW);
		clk_prepare_enable(buzzer_clk);
		buzzer_enabled = 1;
	}
	mutex_unlock(&mutex);
	schedule_delayed_work(&dwork, msecs_to_jiffies(peroid_ms));
}

static void zte_buzzer_disable(void)
{
	if (initialized == 0)
		return;

	cancel_delayed_work_sync(&dwork);
	mutex_lock(&mutex);
	if (buzzer_enabled) {
		clk_disable_unprepare(buzzer_clk);
		gpio_set_value(gpio_en, 0);
		buzzer_enabled = 0;
	}
	mutex_unlock(&mutex);

}

static int buzzer_enable_set(const char *val, struct kernel_param *kp)
{
	int ret;

	if (!gpio_is_valid(gpio_en)) {
		pr_info("%s: buzzer en gpio is invalid\n", __func__);
		return -1;
	}

	ret = param_set_int(val, kp);
	if (ret) {
		pr_err("%s: error setting value %d\n", __func__, ret);
		return ret;
	}

	if (buzzer_enable) {
		wake_lock(&buzzer_wklock);
		zte_buzzer_enable();
	} else {
		zte_buzzer_disable();
		wake_unlock(&buzzer_wklock);
	}
	return 0;
}

module_param_call(buzzer_enable, buzzer_enable_set, param_get_int,
		  &buzzer_enable, 0644);

static const struct of_device_id of_zte_buzzer_match[] = {
	{.compatible = "zte-buzzer",},
	{},
};

static int zte_buzzer_probe(struct platform_device *pdev)
{
	struct pinctrl *pinctrl;
	int rc = 0;

	pr_info("%s: %s\n", __FILE__, __func__);

	pinctrl = devm_pinctrl_get_select_default(&pdev->dev);
	if (IS_ERR(pinctrl)) {
		dev_warn(&pdev->dev,
			 "pins are not configured from the driver\n");
		return -1;
	}

	rc = of_get_named_gpio(pdev->dev.of_node, "zte,buzzer-en", 0);
	if (rc < 0 || !gpio_is_valid(rc)) {
		pr_err("%s, parse gpio error\n", __func__);
		return -1;
	};

	gpio_en = rc;
	gpio_request(gpio_en, "buzzer_en");
	gpio_direction_output(gpio_en, 0);
	rc = of_property_read_u32(pdev->dev.of_node, "zte,peroid", &peroid_ms);
	if (rc < 0) {
		pr_err("%s, parse peroid error\n", __func__);
		return -1;
	}

	buzzer_clk = of_clk_get_by_name(pdev->dev.of_node, "en_clk");
	if (IS_ERR(buzzer_clk)) {
		pr_err("%s, parse en_clk error\n", __func__);
		return -1;
	}

	mutex_init(&mutex);
	wake_lock_init(&buzzer_wklock, WAKE_LOCK_SUSPEND, "buzzer");
	INIT_DELAYED_WORK(&dwork, zte_buzzer_callback);

	initialized = 1;

	return 0;
}

static int zte_buzzer_remove(struct platform_device *pdev)
{
	cancel_delayed_work_sync(&dwork);
	return 0;
}

static struct platform_driver zte_buzzer_driver = {
	.probe		= zte_buzzer_probe,
	.remove		= zte_buzzer_remove,
	.driver		= {
		.name	= "zte-buzzer",
		.owner	= THIS_MODULE,
		.of_match_table = of_match_ptr(of_zte_buzzer_match),
	},
};

module_platform_driver(zte_buzzer_driver);

MODULE_AUTHOR("Raphael Assenat <raph@8d.com>, Trent Piepho <tpiepho@freescale.com>");
MODULE_DESCRIPTION("GPIO LED driver");
MODULE_LICENSE("GPL");
MODULE_ALIAS("platform:leds-gpio");
