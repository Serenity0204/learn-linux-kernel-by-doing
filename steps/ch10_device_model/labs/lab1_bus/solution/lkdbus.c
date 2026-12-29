// SPDX-License-Identifier: GPL-2.0
/*
 * A bus made by hand: devices are created by writing to sysfs, drivers
 * come from other modules, and the driver core puts them together.
 */
#include <linux/atomic.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/wait.h>

#include "lkdbus.h"

static DEFINE_MUTEX(lkd_lock);		/* add and delete, one at a time */
static bool closing;			/* protected by lkd_lock */
static atomic_t live = ATOMIC_INIT(0);
static atomic_t released = ATOMIC_INIT(0);
static DECLARE_WAIT_QUEUE_HEAD(all_gone);

static int lkd_match(struct device *dev, const struct device_driver *drv)
{
	const struct lkd_device_id *id = to_lkd_driver(drv)->id_table;
	struct lkd_device *ldev = to_lkd_device(dev);
	int ret;

	/* driver_override beats the table: only that driver may bind */
	ret = device_match_driver_override(dev, drv);
	if (ret >= 0)
		return ret;

	for (; id && id->type[0]; id++)
		if (!strcmp(id->type, ldev->type))
			return 1;
	return 0;
}

static int lkd_uevent(const struct device *dev, struct kobj_uevent_env *env)
{
	const struct lkd_device *ldev = container_of(dev, struct lkd_device, dev);

	return add_uevent_var(env, "MODALIAS=lkd:%s", ldev->type);
}

static int lkd_probe(struct device *dev)
{
	const struct lkd_driver *drv = to_lkd_driver(dev->driver);

	return drv->probe ? drv->probe(to_lkd_device(dev)) : 0;
}

static void lkd_remove(struct device *dev)
{
	const struct lkd_driver *drv = to_lkd_driver(dev->driver);

	if (drv->remove)
		drv->remove(to_lkd_device(dev));
}

static ssize_t type_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	return sysfs_emit(buf, "%s\n", to_lkd_device(dev)->type);
}
static DEVICE_ATTR_RO(type);

static struct attribute *lkd_dev_attrs[] = {
	&dev_attr_type.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lkd_dev);

/* The last reference is gone: only now may the memory be freed. */
static void lkd_release(struct device *dev)
{
	pr_info("lkdbus: release %s\n", dev_name(dev));
	kfree(to_lkd_device(dev));
	atomic_inc(&released);
	if (atomic_dec_and_test(&live))
		wake_up(&all_gone);
}

static int lkd_add(const char *name, const char *type)
{
	struct lkd_device *ldev;
	struct device *old;
	int ret;

	guard(mutex)(&lkd_lock);

	if (closing)
		return -ENODEV;
	old = bus_find_device_by_name(&lkd_bus_type, NULL, name);
	if (old) {
		put_device(old);
		return -EEXIST;
	}

	ldev = kzalloc(sizeof(*ldev), GFP_KERNEL);
	if (!ldev)
		return -ENOMEM;
	strscpy(ldev->type, type);
	ldev->dev.bus = &lkd_bus_type;
	ldev->dev.release = lkd_release;
	device_initialize(&ldev->dev);	/* from here on: put_device, not kfree */
	atomic_inc(&live);

	ret = dev_set_name(&ldev->dev, "%s", name);
	if (!ret)
		ret = device_add(&ldev->dev);
	if (ret)
		put_device(&ldev->dev);
	return ret;
}

static int lkd_del(const char *name)
{
	struct device *dev;

	guard(mutex)(&lkd_lock);

	dev = bus_find_device_by_name(&lkd_bus_type, NULL, name);
	if (!dev)
		return -ENODEV;
	device_unregister(dev);		/* out of sysfs, unbound */
	put_device(dev);		/* the reference from the search */
	return 0;
}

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
	.match		= lkd_match,
	.uevent		= lkd_uevent,
	.probe		= lkd_probe,
	.remove		= lkd_remove,
	.dev_groups	= lkd_dev_groups,
	.driver_override = true,
};
EXPORT_SYMBOL_GPL(lkd_bus_type);

int __lkd_register_driver(struct lkd_driver *drv, struct module *owner,
			  const char *mod_name)
{
	drv->driver.bus = &lkd_bus_type;
	drv->driver.owner = owner;
	drv->driver.mod_name = mod_name;
	return driver_register(&drv->driver);
}
EXPORT_SYMBOL_GPL(__lkd_register_driver);

void lkd_unregister_driver(struct lkd_driver *drv)
{
	driver_unregister(&drv->driver);
}
EXPORT_SYMBOL_GPL(lkd_unregister_driver);

static int __init lkdbus_init(void)
{
	return bus_register(&lkd_bus_type);
}

static void __exit lkdbus_exit(void)
{
	struct device *dev;

	scoped_guard(mutex, &lkd_lock) {
		closing = true;
		while ((dev = bus_find_device(&lkd_bus_type, NULL, NULL,
					      device_match_any))) {
			device_unregister(dev);
			put_device(dev);
		}
	}
	bus_unregister(&lkd_bus_type);
	/* lkd_release() is code of this module: stay until it has run */
	wait_event(all_gone, !atomic_read(&live));
}
module_init(lkdbus_init);
module_exit(lkdbus_exit);

MODULE_DESCRIPTION("A bus made by hand");
MODULE_LICENSE("GPL");
