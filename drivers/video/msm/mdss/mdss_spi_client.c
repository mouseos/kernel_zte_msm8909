/* Copyright (c) 2017, The Linux Foundation. All rights reserved.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 and
 * only version 2 as published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/spi/spi.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/qpnp/pin.h>
#include <linux/delay.h>

extern const unsigned char gImage_logo[153600];
#define SPI_PANEL_COMMAND_LEN 1
#define MAX_READ_SPEED_HZ	9600000
struct spi_device *mdss_spi_client=NULL;
int dc_gpio;
struct mutex mutex_spi_tx;//yangchafeng add for spi transfer

int mdss_spi_read_data(u8 reg_addr, u8 *data, u8 len)
{
	int rc = 0;
	u32 max_speed_hz;
	struct spi_transfer t[2] = {
		[0] = {
			.tx_buf = &reg_addr,
			.len = 1,
		},
		[1] = {
			.rx_buf = data,
			.len = len,
		}
	};
	struct spi_message m;

	if (!mdss_spi_client) {
		pr_err("%s: spi client not available\n", __func__);
		return -EINVAL;
	}

	mutex_lock(&mutex_spi_tx);
	gpio_set_value(dc_gpio, 0);
	mdss_spi_client->bits_per_word = 8;
	max_speed_hz = mdss_spi_client->max_speed_hz;
	mdss_spi_client->max_speed_hz = MAX_READ_SPEED_HZ;

	spi_message_init(&m);
	spi_message_add_tail(&t[0], &m);
	spi_message_add_tail(&t[1], &m);
	rc = spi_sync(mdss_spi_client, &m);

	mdss_spi_client->max_speed_hz = max_speed_hz;
	gpio_set_value(dc_gpio, 1);
	mutex_unlock(&mutex_spi_tx);

	return rc;
}
int mdss_spi_tx_command(const void *buf)
{
	int rc = 0;
	struct spi_transfer t = {
		.tx_buf = buf,
		.len    = SPI_PANEL_COMMAND_LEN,
	};
	struct spi_message m;

	if (!mdss_spi_client) {
		pr_err("%s: spi client not available\n", __func__);
		return -EINVAL;
	}

	mutex_lock(&mutex_spi_tx);//yangchafeng add for spi transfer
	/*pull down dc gpio indicate this is command*/
	gpio_set_value(dc_gpio, 0);
	mdss_spi_client->bits_per_word = 8;

	spi_message_init(&m);
	spi_message_add_tail(&t, &m);
	rc = spi_sync(mdss_spi_client, &m);
	gpio_set_value(dc_gpio, 1);
	mutex_unlock(&mutex_spi_tx);//yangchafeng add for spi transfer

	return rc;
}

int mdss_spi_tx_parameter(const void *buf, size_t len)
{
	int rc = 0;
	struct spi_transfer t = {
		.tx_buf = buf,
		.len    = len,
	};
	struct spi_message m;

	if (!mdss_spi_client) {
		pr_err("%s: spi client not available\n", __func__);
		return -EINVAL;
	}

	mutex_lock(&mutex_spi_tx);//yangchafeng add for spi transfer
	mdss_spi_client->bits_per_word = 8;

	spi_message_init(&m);
	spi_message_add_tail(&t, &m);
	rc = spi_sync(mdss_spi_client, &m);
	mutex_unlock(&mutex_spi_tx);//yangchafeng add for spi transfer

	return rc;
}

int mdss_spi_tx_pixel(const void *buf, size_t len)
{
	int rc = 0;
	struct spi_transfer t = {
		.tx_buf = buf,
		.len    = len,
		};
	struct spi_message m;
	#ifndef CONFIG_ZTE_LCD_SSD1306B//A23
	unsigned char  cmd_2c[]={0x2c};
	#endif

	if (!mdss_spi_client) {
		pr_err("%s: spi client not available\n", __func__);
		return -EINVAL;
	}

	#ifdef CONFIG_ZTE_LCD_SSD1306B//A25
	mdss_spi_client->bits_per_word = 8;
	#else
	mutex_lock(&mutex_spi_tx);//yangchafeng add for spi transfer
	mdss_spi_client->bits_per_word = 16;
	#endif

	spi_message_init(&m);
	spi_message_add_tail(&t, &m);
	rc = spi_sync(mdss_spi_client, &m);
	#ifdef CONFIG_ZTE_LCD_SSD1306B//A25
	#else
	mutex_unlock(&mutex_spi_tx);//yangchafeng add for spi transfer
	mdss_spi_tx_command(&cmd_2c[0]);
	#endif

	return rc;
}

static int mdss_spi_client_probe(struct spi_device *spidev)
{
	int irq;
	int cs;
	int cpha, cpol, cs_high;
	u32 max_speed;
	struct device_node *np;

	irq = spidev->irq;
	cs = spidev->chip_select;
	cpha = (spidev->mode & SPI_CPHA) ? 1:0;
	cpol = (spidev->mode & SPI_CPOL) ? 1:0;
	cs_high = (spidev->mode & SPI_CS_HIGH) ? 1:0;
	max_speed = spidev->max_speed_hz;
	np = spidev->dev.of_node;
	pr_debug("cs[%x] CPHA[%x] CPOL[%x] CS_HIGH[%x] Max_speed[%d]\n",
		cs, cpha, cpol, cs_high, max_speed);

       dc_gpio = of_get_named_gpio(np, "dc-gpio", 0);
       if (!gpio_is_valid(dc_gpio))
               pr_err("%s %d,spi panel dc gpio is not valid\n",
                                               __func__, __LINE__);


       if (gpio_request(dc_gpio, "dc-gpios"))
               pr_err("%s %d spi panel dc gpio_request failed\n",
                                               __func__, __LINE__);


       if (gpio_direction_output(dc_gpio, 1))
               pr_err("%s %d set spi panel dc gpio direction failed\n",
                                               __func__, __LINE__);

	mdss_spi_client = spidev;
	mutex_init(&mutex_spi_tx);//yangchafeng add for spi transfer

	#ifdef CONFIG_ZTE_LCD_SSD1306B

	#else
	printk("[MSM_LCD]%s:%i display second logo\n",__FUNCTION__,__LINE__);
	mdss_spi_tx_pixel(gImage_logo, 153600);//display second logo
	#endif

	return 0;
}


static const struct of_device_id mdss_spi_dt_match[] = {
	{ .compatible = "qcom,mdss-spi-client" },
	{},
};

static struct spi_driver mdss_spi_client_driver = {
	.probe = mdss_spi_client_probe,
	.driver = {
	.name = "mdss-spi-client",
	.owner  = THIS_MODULE,
	.of_match_table = mdss_spi_dt_match,
	},
};

static int __init mdss_spi_init(void)
{
	int ret;

	ret = spi_register_driver(&mdss_spi_client_driver);

	return 0;
}
module_init(mdss_spi_init);

static void __exit mdss_spi_exit(void)
{
	spi_register_driver(&mdss_spi_client_driver);
}
module_exit(mdss_spi_exit);

