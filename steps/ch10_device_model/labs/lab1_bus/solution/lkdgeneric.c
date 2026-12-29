// SPDX-License-Identifier: GPL-2.0
/*
 * A driver with no ID table: it never takes a device by itself. Userspace
 * has to ask for it through driver_override (as with vfio-pci).
 */
#include "lkdbus.h"

static int lkdgeneric_probe(struct lkd_device *ldev)
{
	dev_info(&ldev->dev, "lkdgeneric: probe\n");
	return 0;
}

static struct lkd_driver lkdgeneric_driver = {
	.probe = lkdgeneric_probe,
	.driver = {
		.name = "lkdgeneric",
	},
};
module_lkd_driver(lkdgeneric_driver);

MODULE_DESCRIPTION("Driver that is only bound by driver_override");
MODULE_LICENSE("GPL");
