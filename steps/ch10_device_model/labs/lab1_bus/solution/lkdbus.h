/* SPDX-License-Identifier: GPL-2.0 */
/* What a driver on the "lkd" bus sees. */
#ifndef LKDBUS_H
#define LKDBUS_H

#include <linux/device.h>
#include <linux/module.h>

#define LKD_NAME_SIZE 20

struct lkd_device_id {
	char type[LKD_NAME_SIZE];
};

struct lkd_device {
	struct device dev;
	char type[LKD_NAME_SIZE];
};

struct lkd_driver {
	const struct lkd_device_id *id_table;	/* ends with an empty entry */
	int (*probe)(struct lkd_device *ldev);
	void (*remove)(struct lkd_device *ldev);
	struct device_driver driver;
};

#define to_lkd_device(d) container_of(d, struct lkd_device, dev)
#define to_lkd_driver(d) container_of_const(d, struct lkd_driver, driver)

extern const struct bus_type lkd_bus_type;

int __lkd_register_driver(struct lkd_driver *drv, struct module *owner,
			  const char *mod_name);
void lkd_unregister_driver(struct lkd_driver *drv);

#define lkd_register_driver(drv) \
	__lkd_register_driver(drv, THIS_MODULE, KBUILD_MODNAME)
#define module_lkd_driver(drv) \
	module_driver(drv, lkd_register_driver, lkd_unregister_driver)

#endif
