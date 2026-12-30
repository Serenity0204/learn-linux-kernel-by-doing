// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 08/2: five mailboxes, /dev/bug1 to /dev/bug5. A mailbox holds one short
 * message: write() leaves it, read() takes it out and sleeps if there is none.
 */
#include <linux/delay.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/sched/signal.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#define BOXES		5
#define MSG_MAX		16

struct box {
	struct mutex lock;		/* protects data and len */
	wait_queue_head_t readq;	/* waiting for a message */
	wait_queue_head_t writeq;	/* waiting for an empty box */
	char data[MSG_MAX];
	size_t len;			/* 0: empty */
	struct miscdevice misc;
};

static struct box boxes[BOXES];

static struct box *to_box(struct file *file)
{
	return container_of(file->private_data, struct box, misc);
}

/*
 * Stands for the slow things a real driver does (reading a register over I2C,
 * for example). It widens a time window so that a race shows every time.
 * Keep the calls: correct code does not care how long this takes.
 */
static void slow_work(unsigned int ms)
{
	msleep(ms);
}

/* Takes the message out. The caller holds the lock. */
static ssize_t take(struct box *b, char __user *buf, size_t count)
{
	ssize_t n = min(count, b->len);

	if (copy_to_user(buf, b->data, n))
		return -EFAULT;
	b->len = 0;
	wake_up_interruptible(&b->writeq);
	return n;
}

static ssize_t box_write(struct file *file, const char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct box *b = to_box(file);
	ssize_t ret = min_t(size_t, count, MSG_MAX);

	if (mutex_lock_interruptible(&b->lock))
		return -ERESTARTSYS;
	if (b->len) {
		ret = -EAGAIN;		/* the box is taken */
	} else if (copy_from_user(b->data, buf, ret)) {
		ret = -EFAULT;
	} else {
		b->len = ret;
		wake_up_interruptible(&b->readq);
	}
	mutex_unlock(&b->lock);
	return ret;
}

static ssize_t bug1_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct box *b = to_box(file);
	ssize_t ret;
	DEFINE_WAIT(wait);

	for (;;) {
		if (mutex_lock_interruptible(&b->lock))
			return -ERESTARTSYS;
		if (b->len)
			break;
		mutex_unlock(&b->lock);

		slow_work(300);
		prepare_to_wait(&b->readq, &wait, TASK_INTERRUPTIBLE);
		/* the state is set: a wake-up from here on cannot be lost */
		if (!READ_ONCE(b->len))
			schedule();
		finish_wait(&b->readq, &wait);
		if (signal_pending(current))
			return -ERESTARTSYS;
	}
	ret = take(b, buf, count);
	mutex_unlock(&b->lock);
	return ret;
}

static ssize_t bug2_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct box *b = to_box(file);
	ssize_t ret;

	if (mutex_lock_interruptible(&b->lock))
		return -ERESTARTSYS;
	while (!b->len) {
		mutex_unlock(&b->lock);	/* the writer needs it */
		if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&b->lock))
			return -ERESTARTSYS;
	}
	ret = take(b, buf, count);
	mutex_unlock(&b->lock);
	return ret;
}

static ssize_t bug3_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct box *b = to_box(file);
	ssize_t ret;

	for (;;) {
		if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
			return -ERESTARTSYS;
		slow_work(100);
		if (mutex_lock_interruptible(&b->lock))
			return -ERESTARTSYS;
		if (b->len)
			break;
		mutex_unlock(&b->lock);	/* somebody was faster */
	}
	ret = take(b, buf, count);
	mutex_unlock(&b->lock);
	return ret;
}

static ssize_t bug4_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct box *b = to_box(file);
	ssize_t ret;

	if (mutex_lock_interruptible(&b->lock))
		return -ERESTARTSYS;
	while (!b->len) {
		mutex_unlock(&b->lock);
		if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
			return -ERESTARTSYS;	/* never 0: that means EOF */
		if (mutex_lock_interruptible(&b->lock))
			return -ERESTARTSYS;
	}
	ret = take(b, buf, count);
	mutex_unlock(&b->lock);
	return ret;
}

/* This function is correct; the bug of /dev/bug5 is elsewhere. */
static ssize_t bug5_read(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	struct box *b = to_box(file);
	ssize_t ret;

	if (mutex_lock_interruptible(&b->lock))
		return -ERESTARTSYS;
	while (!b->len) {
		mutex_unlock(&b->lock);
		if (wait_event_interruptible(b->readq, READ_ONCE(b->len)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&b->lock))
			return -ERESTARTSYS;
	}
	ret = take(b, buf, count);
	mutex_unlock(&b->lock);
	return ret;
}

static __poll_t box_poll(struct file *file, poll_table *wait)
{
	struct box *b = to_box(file);

	poll_wait(file, &b->readq, wait);
	poll_wait(file, &b->writeq, wait);
	if (READ_ONCE(b->len))
		return EPOLLIN | EPOLLRDNORM;
	return EPOLLOUT | EPOLLWRNORM;
}

static const struct file_operations box_fops[BOXES] = {
	{
		.owner	= THIS_MODULE,
		.read	= bug1_read,
		.write	= box_write,
	},
	{
		.owner	= THIS_MODULE,
		.read	= bug2_read,
		.write	= box_write,
	},
	{
		.owner	= THIS_MODULE,
		.read	= bug3_read,
		.write	= box_write,
	},
	{
		.owner	= THIS_MODULE,
		.read	= bug4_read,
		.write	= box_write,
	},
	{
		.owner	= THIS_MODULE,
		.read	= bug5_read,
		.write	= box_write,
		.poll	= box_poll,
	},
};

static int __init buggy_init(void)
{
	static const char * const names[BOXES] = {
		"bug1", "bug2", "bug3", "bug4", "bug5"
	};
	int i, ret;

	for (i = 0; i < BOXES; i++) {
		struct box *b = &boxes[i];

		mutex_init(&b->lock);
		init_waitqueue_head(&b->readq);
		init_waitqueue_head(&b->writeq);
		b->misc.minor = MISC_DYNAMIC_MINOR;
		b->misc.name = names[i];
		b->misc.fops = &box_fops[i];
		ret = misc_register(&b->misc);
		if (ret)
			goto err;
	}
	return 0;

err:
	while (i--)
		misc_deregister(&boxes[i].misc);
	return ret;
}

static void __exit buggy_exit(void)
{
	int i;

	for (i = 0; i < BOXES; i++)
		misc_deregister(&boxes[i].misc);
}

module_init(buggy_init);
module_exit(buggy_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Mailboxes to practise finding waiting bugs");
