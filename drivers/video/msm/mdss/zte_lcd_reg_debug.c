#include "zte_lcd_common.h"

#ifdef ZTE_LCD_DEBUG

struct zte_lcd_reg_debug zte_lcd_reg_debug;


#define SYSFS_FOLDER_NAME "lcd_reg_debug"

extern int mdss_spi_tx_command(const void *buf);
extern int mdss_spi_tx_parameter(const void *buf, size_t len);
extern int mdss_spi_read_data(u8 reg_addr, u8 *data, u8 len);
extern int dump_times;
static void zte_lcd_reg_rw_func(struct zte_lcd_reg_debug *reg_debug)
{
	#ifdef CONFIG_ZTE_LCD_SSD1306B
	int i;
	for(i=0;i<reg_debug->length;i++)
		printk("rwbuf[%d]= %x\n",i,reg_debug->wbuf[i]);
	#else
	unsigned char  cmd_2c[]={0x2c};
	#endif
	
	switch(reg_debug->is_read_mode)
	{
		case 1:
			mdss_spi_read_data(reg_debug->wbuf[0],reg_debug->rbuf,reg_debug->wbuf[1]);
			#ifdef CONFIG_ZTE_LCD_SSD1306B//A25

			#else
			mdss_spi_tx_command(&cmd_2c[0]);
			#endif
			break;
		case 0:
			#ifdef CONFIG_ZTE_LCD_SSD1306B//A25
			for(i=0;i<reg_debug->length;i++)
				mdss_spi_tx_command(&reg_debug->wbuf[i]);
			#else
			mdss_spi_tx_command(&reg_debug->wbuf[0]);
			mdss_spi_tx_parameter(&reg_debug->wbuf[1],reg_debug->length-1);
			mdss_spi_tx_command(&cmd_2c[0]);
			#endif
			break;
		default:
			printk("%s:rw error\n",__FUNCTION__);
			break;
	}
}

static void get_user_sapce_data(const char *buf, size_t count)
{
	int i,length;
	char lcd_status[64]={"0"};
	
	if (count >= sizeof(lcd_status))
	{
	    printk("count=%d  sizeof(lcd_status)=%d\n",count,sizeof(lcd_status));
	    return ;
	}

	strlcpy(lcd_status, buf, count);
	memset(zte_lcd_reg_debug.wbuf,0,32);
	memset(zte_lcd_reg_debug.rbuf,0,32);
	
	#if 0
	for(i=0;i<count;i++)
		printk("lcd_status[%d]=%c  %d\n",i,lcd_status[i],lcd_status[i]);
	#endif
	for(i=0;i<count;i++)
	{
		if (isdigit (lcd_status[i]))
			lcd_status[i]-='0';
		else if (isalpha (lcd_status[i]))
			lcd_status[i]-=(isupper(lcd_status[i]) ? 'A' - 10 : 'a' - 10);
	}

	for(i=0,length=0;i<(count-1);i=i+2,length++)
	{
		zte_lcd_reg_debug.wbuf[length]=lcd_status[i]*16+lcd_status[1+i];
	}

	zte_lcd_reg_debug.length=length; //length is use space write data number

}

static ssize_t sysfs_show_read(struct device *d, struct device_attribute *attr,char *buf)
{
	int i;
	char *s;
	char data_buf[100];
	
	s=&data_buf[0];
        for(i=0;i<zte_lcd_reg_debug.length;i++)
        {
                sprintf(s,"rbuf[%d]=%02x ",i,zte_lcd_reg_debug.rbuf[i]);
                s+=11;
        }

	return sprintf(buf, "read back:%s\n", &data_buf[0]);
}
static ssize_t sysfs_store_dread(struct device *dev,struct device_attribute *attr,const char *buf, size_t count)
{
	int i,length;
	get_user_sapce_data(buf,count);
	length = zte_lcd_reg_debug.wbuf[1];
	if(length<1)
	{
		printk("%s:read length is 0\n",__FUNCTION__);
		return count;
	}
	
	zte_lcd_reg_debug.is_read_mode = 1; // 1 read ,0 write
	
	printk("[MSM_LCD] read cmd = %x length = %x\n",zte_lcd_reg_debug.wbuf[0],length);
	zte_lcd_reg_rw_func(&zte_lcd_reg_debug);

	zte_lcd_reg_debug.length = length;
	for(i=0;i<length;i++)
		printk("read zte_lcd_reg_debug.rbuf[%d]=0x%02x\n",i,zte_lcd_reg_debug.rbuf[i]);
	
	return count;
}

static ssize_t sysfs_store_gread(struct device *dev,struct device_attribute *attr,const char *buf, size_t count)
{
	int i,length;
	get_user_sapce_data(buf,count);
	length = zte_lcd_reg_debug.wbuf[1];
	if(length<1)
	{
		printk("%s:read length is 0\n",__FUNCTION__);
		return count;
	}

	zte_lcd_reg_debug.is_read_mode = 1; // 1 read ,0 write

	printk("[MSM_LCD] read cmd = %x num = %x\n",zte_lcd_reg_debug.wbuf[0],length);
	zte_lcd_reg_rw_func(&zte_lcd_reg_debug);

	zte_lcd_reg_debug.length = length;
	for(i=0;i<length;i++)
		printk("read zte_lcd_reg_debug.rbuf[%d]=0x%02x\n",i,zte_lcd_reg_debug.rbuf[i]);
	
	return count;
}

static ssize_t sysfs_store_dwrite(struct device *dev,struct device_attribute *attr,const char *buf, size_t count)
{
	int length;
	get_user_sapce_data(buf,count);
	length = zte_lcd_reg_debug.length;

	zte_lcd_reg_debug.is_read_mode = 0; // 1 read ,0 write

	zte_lcd_reg_rw_func(&zte_lcd_reg_debug);
	printk("[MSM_LCD]write cmd = 0x%02x length = 0x%02x\n",zte_lcd_reg_debug.wbuf[0],length);

	return count;
}

static ssize_t sysfs_store_gwrite(struct device *dev,struct device_attribute *attr,const char *buf, size_t count)
{
	int length;
	get_user_sapce_data(buf,count);
	length = zte_lcd_reg_debug.length;

	zte_lcd_reg_debug.is_read_mode = 0; // 1 read ,0 write

	zte_lcd_reg_rw_func(&zte_lcd_reg_debug);
	printk("[MSM_LCD] write cmd = 0x%02x length = 0x%02x\n",zte_lcd_reg_debug.wbuf[0],length);

	return count;
}

static ssize_t sysfs_show_reserved(struct device *d, struct device_attribute *attr,char *buf)
{

	return sprintf(buf, "read back:%s\n", zte_lcd_reg_debug.reserved);
}

static ssize_t sysfs_store_reserved(struct device *dev,struct device_attribute *attr,const char *buf, size_t count)
{
	int i;
	get_user_sapce_data(buf,count);

	for(i=0;i<zte_lcd_reg_debug.length;i++)
		printk("write data [%d]=0x%02x\n",i,zte_lcd_reg_debug.wbuf[i]);

	if(zte_lcd_reg_debug.wbuf[0]==0x55)
		dump_times = 0;
	else
		dump_times = -1;
	printk("added by 10175298 :%s:%i dump_times=%d\n",__FUNCTION__,__LINE__,dump_times);
	/******************************* add code here ************************************************/
	
	return count;
}
#ifdef  CONFIG_ZTE_LCD_SPI_RECOVERY
extern bool lcd_recovery_state;
static ssize_t sysfs_store_lcd_recovery(struct device *dev,struct device_attribute *attr,const char *buf, size_t count)
{
        int i;
        get_user_sapce_data(buf,count);

        for(i=0;i<zte_lcd_reg_debug.length;i++)
                printk("write data [%d]=0x%02x\n",i,zte_lcd_reg_debug.wbuf[i]);

        if(zte_lcd_reg_debug.wbuf[0]==0x55)
                lcd_recovery_state = false;
        else
                lcd_recovery_state = true;
        printk("added by 10175298 :%s:%i lcd_recovery_state=%d\n",__FUNCTION__,__LINE__,lcd_recovery_state);

        return count;
}
static DEVICE_ATTR(lcd_recovery, 0600,NULL,sysfs_store_lcd_recovery);
#endif
static DEVICE_ATTR(dread, 0600,sysfs_show_read, sysfs_store_dread);
static DEVICE_ATTR(gread, 0600,sysfs_show_read, sysfs_store_gread);
static DEVICE_ATTR(dwrite, 0600,NULL, sysfs_store_dwrite);
static DEVICE_ATTR(gwrite, 0600,NULL, sysfs_store_gwrite);
static DEVICE_ATTR(reserved, 0600,sysfs_show_reserved, sysfs_store_reserved);

static struct attribute *sysfs_attrs[] = {
	&dev_attr_dread.attr,
	&dev_attr_gread.attr,
	&dev_attr_dwrite.attr,
	&dev_attr_gwrite.attr,
	&dev_attr_reserved.attr,
#ifdef  CONFIG_ZTE_LCD_SPI_RECOVERY
	&dev_attr_lcd_recovery.attr,
#endif
	NULL,
};

static struct attribute_group sysfs_attr_group = {
	.attrs = sysfs_attrs,
};

void zte_lcd_reg_debug_func(struct device_node *node)
{
	int ret;
	struct kobject *vkey_obj;

	vkey_obj = kobject_create_and_add(SYSFS_FOLDER_NAME, NULL);
	if (!vkey_obj) {
		pr_err("%s: unable to create kobject\n",__FUNCTION__);
	}

	ret = sysfs_create_group(vkey_obj, &sysfs_attr_group);
	if (ret) {
		pr_err("%s: failed to create attributes\n",__FUNCTION__);
	}

}
#endif
