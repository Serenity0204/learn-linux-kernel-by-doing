// SPDX-License-Identifier: GPL-2.0
/* The long way to a character device: number, cdev, then make it live. */
#include <linux/cdev.h>
#include <linux/fs.h>
#include <linux/module.h>

static dev_t devno;
static struct cdev *my_cdev;	/* a pointer: see cdev_alloc() below */

static ssize_t my_read(struct file *file, char __user *buf,
		       size_t count, loff_t *ppos)
{
	return simple_read_from_buffer(buf, count, ppos, "via cdev\n", 9);
}

static const struct file_operations my_fops = {
	.owner	= THIS_MODULE,
	.read	= my_read,
};

static int __init my_init(void)
{
	int ret;

	ret = alloc_chrdev_region(&devno, 0, 1, "cdev_demo");	/* 1. number */
	if (ret)
		return ret;

	/*
	 * 2. object. On the heap, not a static struct cdev: its release may
	 * run after cdev_del() has returned, when the module is gone.
	 */
	my_cdev = cdev_alloc();
	if (!my_cdev) {
		ret = -ENOMEM;
		goto err_region;
	}
	my_cdev->ops = &my_fops;
	my_cdev->owner = THIS_MODULE;

	ret = cdev_add(my_cdev, devno, 1);			/* 3. go live */
	if (ret)
		goto err_cdev;

	pr_info("cdev_demo: major %d, minor %d\n", MAJOR(devno), MINOR(devno));
	return 0;

err_cdev:
	kobject_put(&my_cdev->kobj);	/* never added: just drop it */
err_region:
	unregister_chrdev_region(devno, 1);
	return ret;
}

static void __exit my_exit(void)
{
	cdev_del(my_cdev);
	unregister_chrdev_region(devno, 1);
}

module_init(my_init);
module_exit(my_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("cdev registration in three steps");
