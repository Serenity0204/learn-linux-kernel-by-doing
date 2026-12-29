// SPDX-License-Identifier: GPL-2.0
/* Driver of the I2C temperature sensor. */
#include <linux/i2c.h>
#include <linux/module.h>

#include "lkdtemp.h"

static ssize_t temp_mc_show(struct device *dev, struct device_attribute *attr,
			    char *buf)
{
	struct i2c_client *client = to_i2c_client(dev);
	int whole, frac;

	whole = i2c_smbus_read_byte_data(client, LKDTEMP_INT);
	if (whole < 0)
		return whole;
	frac = i2c_smbus_read_byte_data(client, LKDTEMP_FRAC);
	if (frac < 0)
		return frac;
	return sysfs_emit(buf, "%d\n", whole * 1000 + frac * 1000 / 256);
}
static DEVICE_ATTR_RO(temp_mc);

static struct attribute *lkdtemp_attrs[] = {
	&dev_attr_temp_mc.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lkdtemp);

static int lkdtemp_probe(struct i2c_client *client)
{
	int id;

	if (!i2c_check_functionality(client->adapter,
				     I2C_FUNC_SMBUS_BYTE_DATA))
		return -ENODEV;
	id = i2c_smbus_read_byte_data(client, LKDTEMP_ID);
	if (id < 0)
		return dev_err_probe(&client->dev, id, "cannot read ID\n");
	if (id != LKDTEMP_ID_VALUE)
		return dev_err_probe(&client->dev, -ENODEV, "ID 0x%02x\n", id);
	return 0;
}

static const struct of_device_id lkdtemp_of_match[] = {
	{ .compatible = "lkd,temp" },
	{ }
};
MODULE_DEVICE_TABLE(of, lkdtemp_of_match);

/* name of the client: the compatible string without the vendor prefix */
static const struct i2c_device_id lkdtemp_id[] = {
	{ "temp" },
	{ }
};
MODULE_DEVICE_TABLE(i2c, lkdtemp_id);

static struct i2c_driver lkdtemp_driver = {
	.driver = {
		.name = "lkdtemp",
		.of_match_table = lkdtemp_of_match,
		.dev_groups = lkdtemp_groups,
	},
	.probe = lkdtemp_probe,
	.id_table = lkdtemp_id,
};
module_i2c_driver(lkdtemp_driver);

MODULE_DESCRIPTION("Temperature sensor on I2C");
MODULE_LICENSE("GPL");
