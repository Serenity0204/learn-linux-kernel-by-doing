// SPDX-License-Identifier: GPL-2.0
/* Chapter 24 demo: something to crash and something to trace. */
#include <linux/debugfs.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/workqueue.h>

#define CREATE_TRACE_POINTS
#include "oopsdemo_trace.h"

struct demo_dev {
	char name[16];
	unsigned long hits;
	u32 last;
};

static struct demo_dev demo_devs[1] = { { .name = "demo0" } };
static struct dentry *demo_dir;

/* Only device 0 exists. */
static noinline struct demo_dev *demo_lookup(int id)
{
	return id == 0 ? &demo_devs[id] : NULL;
}

static noinline void demo_store(struct demo_dev *d, u32 val)
{
	d->last = val;		/* the bug: d may be NULL */
}

static noinline int demo_work(int id, size_t len)
{
	void *buf = kmalloc(len, GFP_KERNEL);

	if (!buf)
		return -ENOMEM;
	trace_oopsdemo_work(id, len);
	pr_debug("work id=%d len=%zu\n", id, len);
	kfree(buf);
	return 0;
}

static void demo_work_fn(struct work_struct *work)
{
	demo_store(demo_lookup(1), 42);
}

static DECLARE_WORK(demo_crash_work, demo_work_fn);

/* id >= 0: crash in the writing process. id < 0: crash in a kworker. */
static ssize_t crash_write(struct file *file, const char __user *ubuf,
			   size_t count, loff_t *ppos)
{
	int id, ret;

	ret = kstrtoint_from_user(ubuf, count, 0, &id);
	if (ret)
		return ret;
	if (id < 0)
		schedule_work(&demo_crash_work);
	else
		demo_store(demo_lookup(id), 42);
	return count;
}

static ssize_t work_write(struct file *file, const char __user *ubuf,
			  size_t count, loff_t *ppos)
{
	unsigned int n, i;
	int ret;

	ret = kstrtouint_from_user(ubuf, count, 0, &n);
	if (ret)
		return ret;
	for (i = 0; i < min(n, 1000U); i++) {
		ret = demo_work(i, 32 + 8 * (i % 4));
		if (ret)
			return ret;
	}
	return count;
}

static const struct file_operations crash_fops = {
	.owner = THIS_MODULE,
	.write = crash_write,
};

static const struct file_operations work_fops = {
	.owner = THIS_MODULE,
	.write = work_write,
};

static int __init oopsdemo_init(void)
{
	demo_dir = debugfs_create_dir("oopsdemo", NULL);
	debugfs_create_file("crash", 0200, demo_dir, NULL, &crash_fops);
	debugfs_create_file("work", 0200, demo_dir, NULL, &work_fops);
	return 0;
}

static void __exit oopsdemo_exit(void)
{
	debugfs_remove(demo_dir);
	flush_work(&demo_crash_work);
}

module_init(oopsdemo_init);
module_exit(oopsdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 24 oops and ftrace demo");
