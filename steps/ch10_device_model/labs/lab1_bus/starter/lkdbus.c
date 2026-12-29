// SPDX-License-Identifier: GPL-2.0
/*
 * A bus made by hand: devices are created by writing to sysfs, drivers
 * come from other modules, and the driver core puts them together.
 *
 * TODO(1) ... TODO(5) below follow the steps of the lab.
 */
#include <linux/atomic.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/wait.h>

#include "lkdbus.h"

static DEFINE_MUTEX(lkd_lock);		/* add and delete, one at a time */
static atomic_t released = ATOMIC_INIT(0);

/* TODO(2): match, probe and remove */

/* TODO(3): the "type" attribute of a device, and uevent */

/* TODO(1): the release function of a device; count it in "released" */

/* TODO(1): create a device; reject a name that exists */
static int lkd_add(const char *name, const char *type)
{
	return -ENOSYS;
}

/* TODO(1): remove a device */
static int lkd_del(const char *name)
{
	return -ENOSYS;
}

/* "echo 'name type' > add_device" and "echo name > del_device" */
static ssize_t add_device_store(const struct bus_type *bus, const char *buf,
				size_t count)
{
	char name[LKD_NAME_SIZE], type[LKD_NAME_SIZE];
	int ret;

	if (sscanf(buf, "%19s %19s", name, type) != 2)
		return -EINVAL;
	ret = lkd_add(name, type);
	return ret ?: count;
}
static BUS_ATTR_WO(add_device);

static ssize_t del_device_store(const struct bus_type *bus, const char *buf,
				size_t count)
{
	char name[LKD_NAME_SIZE];
	int ret;

	if (sscanf(buf, "%19s", name) != 1)
		return -EINVAL;
	ret = lkd_del(name);
	return ret ?: count;
}
static BUS_ATTR_WO(del_device);

static ssize_t released_show(const struct bus_type *bus, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&released));
}
static BUS_ATTR_RO(released);

static struct attribute *lkd_bus_attrs[] = {
	&bus_attr_add_device.attr,
	&bus_attr_del_device.attr,
	&bus_attr_released.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lkd_bus);

const struct bus_type lkd_bus_type = {
	.name		= "lkd",
	.bus_groups	= lkd_bus_groups,
};
EXPORT_SYMBOL_GPL(lkd_bus_type);

int __lkd_register_driver(struct lkd_driver *drv, struct module *owner,
			  const char *mod_name)
{
	return -ENOSYS;		/* TODO(2) */
}
EXPORT_SYMBOL_GPL(__lkd_register_driver);

void lkd_unregister_driver(struct lkd_driver *drv)
{
	/* TODO(2) */
}
EXPORT_SYMBOL_GPL(lkd_unregister_driver);

static int __init lkdbus_init(void)
{
	return 0;	/* TODO(1): register the bus */
}

static void __exit lkdbus_exit(void)
{
	/* TODO(1): unregister the bus */
	/* TODO(5): remove the devices first, and wait for their release */
}
module_init(lkdbus_init);
module_exit(lkdbus_exit);

MODULE_DESCRIPTION("A bus made by hand");
MODULE_LICENSE("GPL");
