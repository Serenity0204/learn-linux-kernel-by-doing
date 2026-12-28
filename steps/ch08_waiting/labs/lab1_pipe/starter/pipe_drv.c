// SPDX-License-Identifier: GPL-2.0
/* Lab 08/1: /dev/pipe0 and /dev/pipe1, small pipes. Nobody waits yet: TODO(1) to TODO(6). */
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>

#define PIPE_SIZE	64	/* KFIFO needs a power of two */

/* Everything that all openers of one device share. */
struct pipe_dev {
	DECLARE_KFIFO(fifo, unsigned char, PIPE_SIZE);
	struct mutex lock;		/* protects fifo */
	/* TODO(2), TODO(3): wait queues for readers and for writers */
	/* TODO(6): the fasync list */
	struct miscdevice misc;
};

static struct pipe_dev pipes[2];

static struct pipe_dev *to_pipe(struct file *file)
{
	/* misc_open() left the miscdevice in private_data */
	return container_of(file->private_data, struct pipe_dev, misc);
}

static ssize_t pipe_drv_read(struct file *file, char __user *buf,
			     size_t count, loff_t *ppos)
{
	struct pipe_dev *p = to_pipe(file);
	unsigned int copied;
	int ret;

	if (!count)
		return 0;

	if (mutex_lock_interruptible(&p->lock))
		return -ERESTARTSYS;
	/* TODO(1): empty and O_NONBLOCK */
	/* TODO(2): empty: sleep until there is data (TODO(4): or a signal) */
	ret = kfifo_to_user(&p->fifo, buf, count, &copied);
	mutex_unlock(&p->lock);

	if (!copied)
		return ret;	/* 0: empty */
	/* TODO(3): there is room now, wake the writers */
	/* TODO(6): tell them by signal too */
	return copied;
}

static ssize_t pipe_drv_write(struct file *file, const char __user *buf,
			      size_t count, loff_t *ppos)
{
	struct pipe_dev *p = to_pipe(file);
	unsigned int copied;
	int ret;

	if (!count)
		return 0;

	if (mutex_lock_interruptible(&p->lock))
		return -ERESTARTSYS;
	/* TODO(1): full and O_NONBLOCK */
	/* TODO(3): full: sleep until there is room (TODO(4): or a signal) */
	ret = kfifo_from_user(&p->fifo, buf, count, &copied);
	mutex_unlock(&p->lock);

	if (!copied)
		return ret ? ret : -ENOSPC;
	/* TODO(2): there is data now, wake the readers */
	/* TODO(6): tell them by signal too */
	return copied;
}

/* TODO(5): .poll */
/* TODO(6): .fasync */

static const struct file_operations pipe_fops = {
	.owner		= THIS_MODULE,
	.read		= pipe_drv_read,
	.write		= pipe_drv_write,
};

static int __init pipe_init(void)
{
	static const char * const names[] = { "pipe0", "pipe1" };
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(pipes); i++) {
		struct pipe_dev *p = &pipes[i];

		/* all of it ready before misc_register() lets users in */
		INIT_KFIFO(p->fifo);
		mutex_init(&p->lock);
		/* TODO(2), TODO(3): initialise the wait queues */
		p->misc.minor = MISC_DYNAMIC_MINOR;
		p->misc.name = names[i];
		p->misc.fops = &pipe_fops;
		ret = misc_register(&p->misc);
		if (ret)
			goto err;
	}
	return 0;

err:
	while (i--)
		misc_deregister(&pipes[i].misc);
	return ret;
}

static void __exit pipe_exit(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(pipes); i++)
		misc_deregister(&pipes[i].misc);
}

module_init(pipe_init);
module_exit(pipe_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Two tiny pipes");
