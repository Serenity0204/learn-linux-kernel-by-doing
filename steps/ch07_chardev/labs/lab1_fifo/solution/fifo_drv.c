// SPDX-License-Identifier: GPL-2.0
/* Lab 07/1: /dev/fifo0, a small pipe made of 64 bytes of kernel memory. */
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sysfs.h>
#include <linux/uaccess.h>

#include "fifo_ioctl.h"

#define FIFO_SIZE	64	/* KFIFO needs a power of two */

static DEFINE_KFIFO(fifo, unsigned char, FIFO_SIZE);
static DEFINE_MUTEX(fifo_lock);		/* protects fifo */
static atomic_t users = ATOMIC_INIT(0);

static struct miscdevice fifo_misc;

static int fifo_open(struct inode *inode, struct file *file)
{
	dev_info(fifo_misc.this_device, "opened, users=%d\n",
		 atomic_inc_return(&users));
	return 0;
}

static int fifo_release(struct inode *inode, struct file *file)
{
	dev_info(fifo_misc.this_device, "closed, users=%d\n",
		 atomic_dec_return(&users));
	return 0;
}

static ssize_t fifo_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (mutex_lock_interruptible(&fifo_lock))
		return -ERESTARTSYS;
	ret = kfifo_to_user(&fifo, buf, count, &copied);
	mutex_unlock(&fifo_lock);

	/* bytes that did arrive are reported, even if a fault came later */
	if (copied)
		return copied;
	return ret;	/* 0: empty, or -EFAULT */
}

static ssize_t fifo_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	unsigned int copied;
	int ret;

	if (!count)
		return 0;

	if (mutex_lock_interruptible(&fifo_lock))
		return -ERESTARTSYS;
	ret = kfifo_from_user(&fifo, buf, count, &copied);
	mutex_unlock(&fifo_lock);

	if (copied)
		return copied;
	return ret ? ret : -ENOSPC;
}

static long fifo_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	int len;

	switch (cmd) {
	case FIFO_IOC_GET_LEN:
		mutex_lock(&fifo_lock);
		len = kfifo_len(&fifo);
		mutex_unlock(&fifo_lock);
		return put_user(len, (int __user *)arg);
	case FIFO_IOC_CLEAR:
		mutex_lock(&fifo_lock);
		kfifo_reset(&fifo);
		mutex_unlock(&fifo_lock);
		return 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations fifo_fops = {
	.owner		= THIS_MODULE,
	.open		= fifo_open,
	.release	= fifo_release,
	.read		= fifo_read,
	.write		= fifo_write,
	.unlocked_ioctl	= fifo_ioctl,
};

static ssize_t len_show(struct device *dev, struct device_attribute *attr,
			char *buf)
{
	unsigned int len;

	mutex_lock(&fifo_lock);
	len = kfifo_len(&fifo);
	mutex_unlock(&fifo_lock);
	return sysfs_emit(buf, "%u\n", len);
}
static DEVICE_ATTR_RO(len);

static ssize_t capacity_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	return sysfs_emit(buf, "%u\n", kfifo_size(&fifo));
}
static DEVICE_ATTR_RO(capacity);

static struct attribute *fifo_attrs[] = {
	&dev_attr_len.attr,
	&dev_attr_capacity.attr,
	NULL
};
ATTRIBUTE_GROUPS(fifo);

static struct miscdevice fifo_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "fifo0",
	.fops	= &fifo_fops,
	.groups	= fifo_groups,
};

static int __init fifo_init(void)
{
	int ret;

	ret = misc_register(&fifo_misc);
	if (ret)
		return ret;
	pr_info("fifo0: loaded\n");
	return 0;
}

static void __exit fifo_exit(void)
{
	misc_deregister(&fifo_misc);
	pr_info("fifo0: unloaded\n");
}

module_init(fifo_init);
module_exit(fifo_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("A tiny pipe-like character device");
