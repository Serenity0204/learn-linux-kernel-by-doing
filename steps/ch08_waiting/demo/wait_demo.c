// SPDX-License-Identifier: GPL-2.0
/* /dev/waitdemo: read() sleeps until somebody writes. Also a completion. */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/kthread.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

static DECLARE_WAIT_QUEUE_HEAD(readq);
static DEFINE_MUTEX(lock);		/* protects msg and len */
static char msg[64];
static size_t len;

static ssize_t demo_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	ssize_t n;

	if (mutex_lock_interruptible(&lock))
		return -ERESTARTSYS;
	while (!len) {
		mutex_unlock(&lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		pr_info("waitdemo: %s sleeps\n", current->comm);
		if (wait_event_interruptible(readq, READ_ONCE(len)))
			return -ERESTARTSYS;
		pr_info("waitdemo: %s woke up\n", current->comm);
		if (mutex_lock_interruptible(&lock))
			return -ERESTARTSYS;
	}
	n = min(count, len);
	if (copy_to_user(buf, msg, n))
		n = -EFAULT;
	else
		len = 0;
	mutex_unlock(&lock);
	return n;
}

static ssize_t demo_write(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	ssize_t n = min(count, sizeof(msg));

	if (mutex_lock_interruptible(&lock))
		return -ERESTARTSYS;
	if (copy_from_user(msg, buf, n))
		n = -EFAULT;
	else
		WRITE_ONCE(len, n);	/* first the condition ... */
	mutex_unlock(&lock);
	wake_up_interruptible(&readq);	/* ... then the wake-up */
	return n;
}

static const struct file_operations demo_fops = {
	.owner	= THIS_MODULE,
	.read	= demo_read,
	.write	= demo_write,
};

static struct miscdevice demo_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "waitdemo",
	.fops	= &demo_fops,
};

/* completion: "tell me when that one job is done" */
static int demo_worker(void *arg)
{
	struct completion *done = arg;

	msleep(100);
	pr_info("waitdemo: worker finished\n");
	complete(done);
	return 0;
}

static int __init demo_init(void)
{
	DECLARE_COMPLETION_ONSTACK(done);
	struct task_struct *t;

	t = kthread_run(demo_worker, &done, "waitdemo_worker");
	if (IS_ERR(t))
		return PTR_ERR(t);
	pr_info("waitdemo: init waits for the worker\n");
	wait_for_completion(&done);	/* "done" lives on this stack */
	pr_info("waitdemo: init goes on\n");
	return misc_register(&demo_misc);
}

static void __exit demo_exit(void)
{
	misc_deregister(&demo_misc);
}

module_init(demo_init);
module_exit(demo_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Sleeping readers and a completion");
