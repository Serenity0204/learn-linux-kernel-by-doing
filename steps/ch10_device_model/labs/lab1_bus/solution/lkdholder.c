// SPDX-License-Identifier: GPL-2.0
/*
 * Test helper: keeps a reference to a device (parameter "name") until it
 * is unloaded, the way an open file or another driver would.
 */
#include <linux/module.h>

#include "lkdbus.h"

static char *name = "dev0";
module_param(name, charp, 0444);

static struct device *held;

static int __init lkdholder_init(void)
{
	held = bus_find_device_by_name(&lkd_bus_type, NULL, name);
	return held ? 0 : -ENODEV;
}

static void __exit lkdholder_exit(void)
{
	/* the device may be gone from the bus, its memory is still there */
	pr_info("lkdholder: dropping %s\n", dev_name(held));
	put_device(held);
}
module_init(lkdholder_init);
module_exit(lkdholder_exit);

MODULE_DESCRIPTION("Keeps a reference to a device of the lkd bus");
MODULE_LICENSE("GPL");
