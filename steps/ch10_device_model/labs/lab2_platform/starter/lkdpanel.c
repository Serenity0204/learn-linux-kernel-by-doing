// SPDX-License-Identifier: GPL-2.0
/*
 * A "front panel": a register block, two properties, one LED on a GPIO
 * line and a temperature sensor on I2C, all described in the device tree.
 */
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/property.h>

#include "lkdtemp.h"

struct lkdpanel {
	void __iomem *regs;
	const char *label;
	u32 period_ms;
	struct gpio_desc *led;
	int led_state;
	struct i2c_client *sensor;
};

static ssize_t magic_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct lkdpanel *p = dev_get_drvdata(dev);

	if (!p->regs)
		return -ENODEV;
	return sysfs_emit(buf, "0x%08x\n", readl(p->regs));
}
static DEVICE_ATTR_RO(magic);

static ssize_t label_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct lkdpanel *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%s\n", p->label ?: "");
}
static DEVICE_ATTR_RO(label);

static ssize_t period_ms_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct lkdpanel *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%u\n", p->period_ms);
}
static DEVICE_ATTR_RO(period_ms);

static ssize_t led_show(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	struct lkdpanel *p = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", p->led_state);
}

static ssize_t led_store(struct device *dev, struct device_attribute *attr,
			 const char *buf, size_t count)
{
	/* TODO(4): parse "0" or "1", set the GPIO and p->led_state */
	return -ENODEV;
}
static DEVICE_ATTR_RW(led);

static ssize_t sensor_mc_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct lkdpanel *p = dev_get_drvdata(dev);
	int whole, frac;

	if (!p->sensor)
		return -ENODEV;
	whole = i2c_smbus_read_byte_data(p->sensor, LKDTEMP_INT);
	frac = i2c_smbus_read_byte_data(p->sensor, LKDTEMP_FRAC);
	if (whole < 0 || frac < 0)
		return -EIO;
	return sysfs_emit(buf, "%d\n", whole * 1000 + frac * 1000 / 256);
}
static DEVICE_ATTR_RO(sensor_mc);

static struct attribute *lkdpanel_attrs[] = {
	&dev_attr_magic.attr,
	&dev_attr_label.attr,
	&dev_attr_period_ms.attr,
	&dev_attr_led.attr,
	&dev_attr_sensor_mc.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lkdpanel);

static int lkdpanel_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct lkdpanel *p;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	platform_set_drvdata(pdev, p);

	/* TODO(2): map the registers */

	/* TODO(3): read the properties */

	/* TODO(4): get the LED's GPIO */

	/* TODO(6): get the sensor, or ask to be probed later */

	dev_info(dev, "panel ready\n");
	return 0;
}

/* TODO(1): the table of compatible strings, and MODULE_DEVICE_TABLE */

static struct platform_driver lkdpanel_driver = {
	.probe = lkdpanel_probe,
	.driver = {
		.name = "lkdpanel",
		/* TODO(1): of_match_table */
		.dev_groups = lkdpanel_groups,
	},
};
module_platform_driver(lkdpanel_driver);

MODULE_DESCRIPTION("Platform driver of a front panel");
MODULE_LICENSE("GPL");
