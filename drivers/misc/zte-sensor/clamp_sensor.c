#include <linux/of_gpio.h>
#include <linux/slab.h>
#include <linux/irq.h>
#include <linux/kernel.h>
#include <linux/errno.h>
#include <linux/interrupt.h>
#include <linux/platform_device.h>
#include <linux/input.h>
#include <linux/workqueue.h>
#include <linux/module.h>

/**
 * struct clamp_platform_data - clamp device pin control state holder
 * @switch_ctrl_gpio: 
 * @chg_ctrl_gpio: start charging if this gpio output high, stop charging if it is high
 * @alarm_ctrl_gpio: 
 * @alarm_status_gpio: 
 */
struct clamp_platform_data
{
	struct input_dev *idev;
	int alarm_status_gpio;
	int alarm_irq;
	struct delayed_work alarm_check_work;
};

static struct clamp_platform_data  clamp_data;


static int clamp_alarm_status = 0;



module_param(clamp_alarm_status, int, S_IRUGO);

static int alarm_status_tmp = 0;

static void alarm_check_work_fn(struct work_struct *work)
{

	struct delayed_work *dwork = to_delayed_work(work);
	struct clamp_platform_data *clamp_chip = container_of(dwork, struct clamp_platform_data,
							alarm_check_work);
	int current_alarm_status = gpio_get_value(clamp_chip->alarm_status_gpio);
	if(current_alarm_status != alarm_status_tmp)
		return;
	
	if(current_alarm_status) {
		input_report_key(clamp_chip->idev, KEY_CLAMP_ALARM_ON, 1);
		input_sync(clamp_chip->idev);
		input_report_key(clamp_chip->idev, KEY_CLAMP_ALARM_ON, 0);
		clamp_alarm_status = 1;
	} else {
		input_report_key(clamp_chip->idev, KEY_CLAMP_ALARM_OFF, 1);
		input_sync(clamp_chip->idev);
		input_report_key(clamp_chip->idev, KEY_CLAMP_ALARM_OFF, 0);
		clamp_alarm_status = 0;
	}
	input_sync(clamp_chip->idev);

}

static irqreturn_t clamp_alarm_irq_handler(int irq, void *data)
{
	struct clamp_platform_data *clamp_chip = (struct clamp_platform_data *)data;

	cancel_delayed_work(&(clamp_chip->alarm_check_work));
	alarm_status_tmp = gpio_get_value(clamp_chip->alarm_status_gpio);

	schedule_delayed_work(&(clamp_chip->alarm_check_work),  msecs_to_jiffies(200));
	return IRQ_HANDLED;
}



int clamp_initialized = 0;
static int clamp_init(struct platform_device * pdev )
{
	int ret = 0;
	struct pinctrl *pinctrl;

	pr_info("clamp_init entered.");

	pinctrl = devm_pinctrl_get_select_default(&pdev->dev);
	if (IS_ERR(pinctrl)) {
			dev_err(&pdev->dev, "pins are not configured from the driver");
		    return -ENODEV;
	}
	
	if(pdev->dev.of_node){

		ret = of_get_named_gpio(pdev->dev.of_node, "alarm-status-gpio", 0);
		if(gpio_is_valid(ret)) {
			clamp_data.alarm_status_gpio = ret;
			ret = gpio_request(clamp_data.alarm_status_gpio, "clamp_alarm_status");
			if(ret) {
				dev_err(&pdev->dev, "alarm-status-gpio request failed");
				goto err_return;
			}
			gpio_direction_input(clamp_data.alarm_status_gpio);
		} else {
			dev_err(&pdev->dev, "alarm-status-gpio get failed");
		}
	}

	clamp_data.idev = input_allocate_device();
	if (clamp_data.idev == NULL) {
		dev_err(&pdev->dev, "allocate input device failed\n");
		ret = -ENOMEM;;
		goto err_return;
	}
	clamp_data.idev->name = "clamp_alarm";
	__set_bit(EV_KEY, clamp_data.idev->evbit);
	input_set_capability(clamp_data.idev, EV_KEY, KEY_CLAMP_ALARM_ON);
	input_set_capability(clamp_data.idev, EV_KEY, KEY_CLAMP_ALARM_OFF);
	ret = input_register_device(clamp_data.idev);
	if (ret) {
		dev_err(&pdev->dev, "register input device failed\n");
		goto err_return;
	}

	if(gpio_get_value(clamp_data.alarm_status_gpio))
		clamp_alarm_status = 1;
	else
		clamp_alarm_status = 0;

	INIT_DELAYED_WORK(&(clamp_data.alarm_check_work), alarm_check_work_fn);

	clamp_data.alarm_irq = gpio_to_irq(clamp_data.alarm_status_gpio);
	ret = request_irq(clamp_data.alarm_irq, clamp_alarm_irq_handler, IRQ_TYPE_EDGE_BOTH,  "clamp_alarm", &clamp_data);

	enable_irq_wake(clamp_data.alarm_irq);

	pr_info("clamp probe success, gpio: alarm-status %d", clamp_data.alarm_status_gpio);
	clamp_initialized = 1;
	
	return 0;

	err_return:
		return ret;
}

		
static int clamp_exit(struct platform_device * pdev)
{
	gpio_free(clamp_data.alarm_status_gpio);
	return 0;
}



static struct of_device_id clamp_match_table[] = {
	{ .compatible = "clamp,clamp-chip", },
	{ },
};
struct platform_driver clamp_chip_driver =
{
	.probe = clamp_init,
	.remove = clamp_exit,
	.driver = {
		.name	= "clamp_chip",
		.of_match_table = clamp_match_table, 
	},

};
module_platform_driver(clamp_chip_driver);

