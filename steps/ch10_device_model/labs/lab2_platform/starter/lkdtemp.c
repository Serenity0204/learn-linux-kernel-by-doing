// SPDX-License-Identifier: GPL-2.0
/* Driver of the I2C temperature sensor. */
#include <linux/i2c.h>
#include <linux/module.h>

#include "lkdtemp.h"

/* TODO(5): a sysfs file "temp_mc": the temperature in thousandths of a degree */

static int lkdtemp_probe(struct i2c_client *client)
{
	/* TODO(5): check the functionality of the adapter and the ID register */
	return -ENODEV;
}

/* TODO(5): compatible strings and i2c_device_id */
static const struct i2c_device_id lkdtemp_id[] = {
	{ }
};
MODULE_DEVICE_TABLE(i2c, lkdtemp_id);

static struct i2c_driver lkdtemp_driver = {
	.driver = {
		.name = "lkdtemp",
	},
	.probe = lkdtemp_probe,
	.id_table = lkdtemp_id,
};
module_i2c_driver(lkdtemp_driver);

MODULE_DESCRIPTION("Temperature sensor on I2C");
MODULE_LICENSE("GPL");
