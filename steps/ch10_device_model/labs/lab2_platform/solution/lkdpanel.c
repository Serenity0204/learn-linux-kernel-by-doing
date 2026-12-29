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
	struct lkdpanel *p = dev_get_drvdata(dev);
	bool on;
	int ret;

	if (!p->led)
		return -ENODEV;
	ret = kstrtobool(buf, &on);
	if (ret)
		return ret;
	p->led_state = on;
	/* logical value: gpiolib applies GPIO_ACTIVE_LOW for us */
	gpiod_set_value_cansleep(p->led, on);
	return count;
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

static void lkdpanel_put_sensor(void *client)
{
	put_device(&((struct i2c_client *)client)->dev);
}

/* "lkd,sensor" is optional; if it is there, the panel needs its driver */
static int lkdpanel_get_sensor(struct device *dev, struct lkdpanel *p)
{
	struct device_node *np;
	struct i2c_client *client;
	int ret;

	np = of_parse_phandle(dev->of_node, "lkd,sensor", 0);
	if (!np)
		return 0;
	client = of_find_i2c_device_by_node(np);
	of_node_put(np);
	if (!client)
		return dev_err_probe(dev, -EPROBE_DEFER, "no sensor yet\n");
	ret = devm_add_action_or_reset(dev, lkdpanel_put_sensor, client);
	if (ret)
		return ret;
	if (!device_is_bound(&client->dev))
		return dev_err_probe(dev, -EPROBE_DEFER,
				     "sensor has no driver yet\n");
	/* unbind the panel first if the sensor's driver goes away */
	if (!device_link_add(dev, &client->dev, DL_FLAG_AUTOREMOVE_CONSUMER))
		return -EINVAL;
	p->sensor = client;
	return 0;
}

static int lkdpanel_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct lkdpanel *p;
	int ret;

	p = devm_kzalloc(dev, sizeof(*p), GFP_KERNEL);
	if (!p)
		return -ENOMEM;
	platform_set_drvdata(pdev, p);

	p->regs = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(p->regs))
		return PTR_ERR(p->regs);

	ret = device_property_read_string(dev, "lkd,label", &p->label);
	if (ret)
		return dev_err_probe(dev, ret, "lkd,label is missing\n");
	p->period_ms = 500;	/* kept if the property is not there */
	device_property_read_u32(dev, "lkd,period-ms", &p->period_ms);

	p->led = devm_gpiod_get(dev, "led", GPIOD_OUT_LOW);
	if (IS_ERR(p->led))
		return dev_err_probe(dev, PTR_ERR(p->led), "no LED\n");

	ret = lkdpanel_get_sensor(dev, p);
	if (ret)
		return ret;

	dev_info(dev, "panel \"%s\" ready\n", p->label);
	return 0;
}

static const struct of_device_id lkdpanel_of_match[] = {
	{ .compatible = "lkd,panel" },
	{ }
};
MODULE_DEVICE_TABLE(of, lkdpanel_of_match);

static struct platform_driver lkdpanel_driver = {
	.probe = lkdpanel_probe,
	.driver = {
		.name = "lkdpanel",
		.of_match_table = lkdpanel_of_match,
		.dev_groups = lkdpanel_groups,
	},
};
module_platform_driver(lkdpanel_driver);

MODULE_DESCRIPTION("Platform driver of a front panel");
MODULE_LICENSE("GPL");
