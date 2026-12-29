// SPDX-License-Identifier: GPL-2.0
/* Lab 08/3: /dev/worker. It has no thread and computes nothing: TODO(1) to TODO(4). */
#include <linux/completion.h>
#include <linux/fs.h>
#include <linux/kref.h>
#include <linux/kthread.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#include "worker.h"

/* one job; TODO(2), TODO(3): add what waiting and freeing need */
struct request {
	struct list_head node;
	u32 input, work_ms;
	u32 result;
	int status;
};

/* what WORK_STAT reports: keep these up to date */
static unsigned int queued, busy;		/* TODO(2) */
static atomic_t live = ATOMIC_INIT(0);		/* TODO(2): requests not yet freed */

/* TODO(1): the wait queue and the thread */
/* TODO(2): the list of requests and its lock */

static int request_submit(struct work_args *args)
{
	/* TODO(2): make a request, queue it, wait until the thread has done it */
	/* TODO(3): timeout_ms and signals */
	/* TODO(4): after WORK_STOP: -ESHUTDOWN */
	return -EOPNOTSUPP;
}

static long worker_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *uarg = (void __user *)arg;
	struct work_stat stat;
	struct work_args args;
	int ret;

	switch (cmd) {
	case WORK_SUBMIT:
		if (copy_from_user(&args, uarg, sizeof(args)))
			return -EFAULT;
		ret = request_submit(&args);
		if (!ret && copy_to_user(uarg, &args, sizeof(args)))
			return -EFAULT;
		return ret;
	/* TODO(4): WORK_STOP and WORK_START */
	case WORK_STAT:
		stat.queued = READ_ONCE(queued);
		stat.busy = READ_ONCE(busy);
		stat.live = atomic_read(&live);
		return copy_to_user(uarg, &stat, sizeof(stat)) ? -EFAULT : 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations worker_fops = {
	.owner		= THIS_MODULE,	/* an open file keeps the module loaded */
	.unlocked_ioctl	= worker_ioctl,
	.compat_ioctl	= compat_ptr_ioctl,
};

static struct miscdevice worker_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "worker",
	.fops	= &worker_fops,
};

static int __init worker_init(void)
{
	/* TODO(1): start the thread "lkd_worker", before the device appears */
	return misc_register(&worker_misc);
}

static void __exit worker_exit(void)
{
	misc_deregister(&worker_misc);
	/* TODO(1): stop the thread */
}

module_init(worker_init);
module_exit(worker_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 08/3: completion and kernel threads");
