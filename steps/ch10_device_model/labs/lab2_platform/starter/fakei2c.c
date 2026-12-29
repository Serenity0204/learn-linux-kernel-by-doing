// SPDX-License-Identifier: GPL-2.0
/*
 * Given to you: an I2C controller that exists only in software, with one
 * temperature sensor at address 0x48 behind it. It binds to the device
 * tree node "lkd,fake-i2c"; the I2C core then creates a client for every
 * child node of that node, as it does for a real controller.
 */
#include <linux/i2c.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#include "lkdtemp.h"

#define SENSOR_ADDR	0x48

static int fakei2c_smbus_xfer(struct i2c_adapter *adap, u16 addr,
			      unsigned short flags, char read_write, u8 command,
			      int size, union i2c_smbus_data *data)
{
	if (addr != SENSOR_ADDR)
		return -ENXIO;		/* nobody acknowledges */
	if (size != I2C_SMBUS_BYTE_DATA || read_write != I2C_SMBUS_READ)
		return -EOPNOTSUPP;

	switch (command) {
	case LKDTEMP_INT:
		data->byte = 23;
		break;
	case LKDTEMP_FRAC:
		data->byte = 0x80;	/* .5 */
		break;
	case LKDTEMP_ID:
		data->byte = LKDTEMP_ID_VALUE;
		break;
	default:
		data->byte = 0;
	}
	return 0;
}

static u32 fakei2c_func(struct i2c_adapter *adap)
{
	return I2C_FUNC_SMBUS_BYTE_DATA;
}

static const struct i2c_algorithm fakei2c_algo = {
	.smbus_xfer = fakei2c_smbus_xfer,
	.functionality = fakei2c_func,
};

static int fakei2c_probe(struct platform_device *pdev)
{
	struct i2c_adapter *adap;

	adap = devm_kzalloc(&pdev->dev, sizeof(*adap), GFP_KERNEL);
	if (!adap)
		return -ENOMEM;
	adap->owner = THIS_MODULE;
	adap->algo = &fakei2c_algo;
	adap->dev.parent = &pdev->dev;
	adap->dev.of_node = pdev->dev.of_node;
	strscpy(adap->name, "lkd fake i2c");
	return devm_i2c_add_adapter(&pdev->dev, adap);
}

static const struct of_device_id fakei2c_of_match[] = {
	{ .compatible = "lkd,fake-i2c" },
	{ }
};
MODULE_DEVICE_TABLE(of, fakei2c_of_match);

static struct platform_driver fakei2c_driver = {
	.probe = fakei2c_probe,
	.driver = {
		.name = "fakei2c",
		.of_match_table = fakei2c_of_match,
	},
};
module_platform_driver(fakei2c_driver);

MODULE_DESCRIPTION("Software I2C controller with a temperature sensor");
MODULE_LICENSE("GPL");
