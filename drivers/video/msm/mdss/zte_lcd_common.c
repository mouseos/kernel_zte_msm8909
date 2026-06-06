#include "zte_lcd_common.h"
#include "mdss_spi_panel.h"

struct spi_panel_data *g_zte_ctrl_pdata=NULL;

static int zte_lcd_proc_info_show(struct seq_file *m, void *v)
{
	seq_printf(m, "%s\n", g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_panel_name);
	return 0;
}
static int zte_lcd_proc_info_open(struct inode *inode, struct file *file)
{
	return single_open(file, zte_lcd_proc_info_show, NULL);
}
static const struct file_operations zte_lcd_common_func_proc_fops = {
	.owner		= THIS_MODULE,
	.open		= zte_lcd_proc_info_open,
	.read		= seq_read,
	.llseek		= seq_lseek,
	.release	= single_release,
};
static int zte_lcd_proc_info_display(struct spi_panel_data *ctrl_pdata,struct device_node *node)
{
	const char * panel_name;

	proc_create_data("driver/lcd_id", 0, NULL, &zte_lcd_common_func_proc_fops, NULL);
	panel_name = of_get_property(node,"zte,lcd-proc-panel-name", NULL);
	if (!panel_name)
	{
		ZTE_LCD_LOG("%s:%d, panel name not found!\n",__func__, __LINE__);
		strcpy(ctrl_pdata->zte_lcd_ctrl.lcd_panel_name,"0");
		return -1;
	}
	else
	{
		ZTE_LCD_LOG("%s: Panel Name = %s\n", __func__, panel_name);
		strcpy(ctrl_pdata->zte_lcd_ctrl.lcd_panel_name,panel_name);
		return 0;
	}

}

//=====================================  begin   ===========================================
#ifdef CONFIG_ZTE_LCD_BACKLEVEL_CURVE
/*
if use this func,you can canel the code MDSS_BRIGHT_TO_BL in mdss_fb_set_bl_brightness() of mdss_fb.c
*/
unsigned char zte_backlight[256]={
0,1,2,2,2,3,4,5,6,7,8,8,9,9,10,10,
11,11,11,12,12,13,13,14,14,15,15,16,16,16,17,17,
18,18,19,19,20,20,21,21,21,22,22,23,23,24,24,25,
25,26,27,27,28,28,29,29,30,30,31,32,32,33,33,34,
35,35,36,37,37,38,39,39,40,41,41,42,43,43,44,45,
46,46,47,48,48,49,50,51,52,52,53,54,55,56,56,57,
58,59,60,61,61,62,63,64,65,66,67,68,69,69,70,71,
72,73,74,75,76,77,78,79,80,81,82,83,84,85,86,86,
87,88,89,90,91,92,93,94,95,96,97,98,99,100,101,102,
103,104,105,106,107,108,109,110,111,112,113,114,115,116,117,118,
119,120,121,122,123,124,125,126,127,128,129,130,131,132,133,134,
135,136,137,138,139,140,142,143,144,145,146,147,148,150,151,152,
153,155,156,157,158,160,161,162,164,165,167,168,169,171,172,174,
175,177,178,180,181,183,184,186,188,189,191,192,194,196,197,199,
201,202,204,206,208,209,211,213,214,216,218,220,221,223,225,227,
229,230,232,234,236,238,239,241,243,245,247,248,250,252,254,255
};
int  zte_covert_backlevel_function(int level,u32 bl_max)
{
	int bl,covert_level;

	if(bl_max>255)
	{
		bl = level/16;
		covert_level = 4095*zte_backlight[bl]/255;
	}
	else
	{
		covert_level = zte_backlight[level];
	}

	return covert_level;
}
#endif

extern void zte_lcd_reg_debug_func(struct device_node *node);


#ifdef CONFIG_ZTE_LCD_GPIO_CTRL_POWER
#ifdef CONFIG_ZTE_LCD_SSD1306B
static int zte_ssd1305_12v_power_enable(int enable)
{
        if (g_zte_ctrl_pdata == NULL) {
                pr_err("%s: Invalid input data\n", __func__);
                return -EINVAL;
        }
	if(enable)
	{
	if(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw> 0)
	{
		gpio_set_value((g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw), 1);
		msleep(10);
	}
	if(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc> 0)
	{
		gpio_set_value((g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc), 1);
		msleep(20);
	}
	}
	else
	{
	if(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc > 0)
	{
		gpio_set_value((g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc), 0);
		msleep(10);
	}
	if(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw > 0)
	{
		gpio_set_value((g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw), 0);
		//msleep(10);
	}
	}
	return 0;
}
#endif
static int zte_gpio_ctrl_lcd_power_enable(int enable)
{
	if (g_zte_ctrl_pdata == NULL) {
		pr_err("%s: Invalid input data\n", __func__);
		return -EINVAL;
	}

	ZTE_LCD_LOG("%s:%s disp_power_en_gpio\n",__func__,enable?"enable":"diable");
	if (enable)
	{	
		if(g_zte_ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio> 0)
		{
               	 gpio_set_value((g_zte_ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio), 1);
		}	
	}
	else
	{	
		if(g_zte_ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio> 0)
               	 gpio_set_value((g_zte_ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio), 0);	
	}
	return 0;
}
static int zte_gpio_ctrl_lcd_power_init(struct spi_panel_data *ctrl_pdata,struct device_node *node)
{
	#ifdef CONFIG_ZTE_LCD_SSD1306B
	g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw= of_get_named_gpio(node,"zte,lcd_12v_sw", 0);
        if (!gpio_is_valid(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw)) {
                ZTE_LCD_LOG("%s:%d, qcom,disp_avdd_en_gpio not specified\n", __func__, __LINE__);
        }
        else{
                if (gpio_request(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw,"lcd_12v_sw")) {
                        ZTE_LCD_LOG("request lcd_12v_sw failed\n");
                }else{
                    gpio_direction_output(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_sw, 1);//config gpio to output
                    ZTE_LCD_LOG("%s:request lcd_12v_sw sucess\n",__func__);
                }
        }
	g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc= of_get_named_gpio(node,"zte,lcd_12v_dcdc", 0);
        if (!gpio_is_valid(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc)) {
                ZTE_LCD_LOG("%s:%d, qcom,lcd_12v_dcdc not specified\n", __func__, __LINE__);
        }
        else{
                if (gpio_request(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc,"lcd_12v_dcdc")) {
                        ZTE_LCD_LOG("request lcd_12v_dcdc failed\n");
                }else{
                    gpio_direction_output(g_zte_ctrl_pdata->zte_lcd_ctrl.lcd_12v_dcdc, 1);//config gpio to output
                    ZTE_LCD_LOG("%s:request lcd_12v_dcdc sucess\n",__func__);
                }
        }
	#endif

	ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio = of_get_named_gpio(node,"zte,disp_iovdd_en_gpio", 0);
        if (!gpio_is_valid(ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio)) {
                ZTE_LCD_LOG("%s:%d, qcom,disp_iovdd_en_gpio not specified %d\n", __func__, __LINE__,ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio);
        }
        else{
                if (gpio_request(ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio,"disp_iovdd_en_gpio")) {
                        ZTE_LCD_LOG("request disp_iovdd_en_gpio failed %d\n",ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio);
                }else{
                    gpio_direction_output(ctrl_pdata->zte_lcd_ctrl.disp_iovdd_en_gpio, 1);//config gpio to output
                    ZTE_LCD_LOG("%s:request disp_iovdd_en_gpio sucess\n",__func__);
                }
        }

	return 0;
}
#endif
//=====================================  end      ===========================================


void  zte_lcd_common_func(struct spi_panel_data *ctrl_pdata,struct device_node *node)
{

	g_zte_ctrl_pdata = ctrl_pdata;


    
	zte_lcd_proc_info_display(ctrl_pdata,node);

	zte_lcd_reg_debug_func(node);
	
	#ifdef CONFIG_ZTE_LCD_GPIO_CTRL_POWER
	zte_gpio_ctrl_lcd_power_init(ctrl_pdata,node);
	g_zte_ctrl_pdata->zte_lcd_ctrl.gpio_enable_lcd_power = zte_gpio_ctrl_lcd_power_enable;
	#ifdef CONFIG_ZTE_LCD_SSD1306B
	g_zte_ctrl_pdata->zte_lcd_ctrl.gpio_enable_ssd1305_12v_power = zte_ssd1305_12v_power_enable;
	#endif
	#endif

	#ifdef CONFIG_ZTE_LCD_BACKLEVEL_CURVE
	g_zte_ctrl_pdata->zte_lcd_ctrl.zte_covert_brightness = zte_covert_backlevel_function;
	#endif	
}
