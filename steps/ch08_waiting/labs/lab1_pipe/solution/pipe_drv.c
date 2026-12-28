// SPDX-License-Identifier: GPL-2.0
/* Lab 08/1: /dev/pipe0 and /dev/pipe1, small pipes that make you wait. */
#include <linux/fs.h>
#include <linux/kfifo.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/poll.h>
#include <linux/uaccess.h>
#include <linux/wait.h>

#define PIPE_SIZE	64	/* KFIFO needs a power of two */

/* Everything that all openers of one device share. */
struct pipe_dev {
	DECLARE_KFIFO(fifo, unsigned char, PIPE_SIZE);
	struct mutex lock;		/* protects fifo */
	wait_queue_head_t readq;	/* readers wait here for data */
	wait_queue_head_t writeq;	/* writers wait here for room */
	struct fasync_struct *fasync;	/* who wants SIGIO */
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
	while (kfifo_is_empty(&p->fifo)) {
		mutex_unlock(&p->lock);	/* the writer needs it */
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(p->readq,
					     !kfifo_is_empty(&p->fifo)))
			return -ERESTARTSYS;
		/* another reader may be faster: check again under the lock */
		if (mutex_lock_interruptible(&p->lock))
			return -ERESTARTSYS;
	}
	ret = kfifo_to_user(&p->fifo, buf, count, &copied);
	mutex_unlock(&p->lock);

	if (!copied)
		return ret;
	wake_up_interruptible(&p->writeq);
	kill_fasync(&p->fasync, SIGIO, POLL_OUT);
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
	while (kfifo_is_full(&p->fifo)) {
		mutex_unlock(&p->lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(p->writeq,
					     !kfifo_is_full(&p->fifo)))
			return -ERESTARTSYS;
		if (mutex_lock_interruptible(&p->lock))
			return -ERESTARTSYS;
	}
	ret = kfifo_from_user(&p->fifo, buf, count, &copied);
	mutex_unlock(&p->lock);

	if (!copied)
		return ret;
	wake_up_interruptible(&p->readq);
	kill_fasync(&p->fasync, SIGIO, POLL_IN);
	return copied;
}

static __poll_t pipe_drv_poll(struct file *file, poll_table *wait)
{
	struct pipe_dev *p = to_pipe(file);
	__poll_t mask = 0;

	/* register first, look afterwards; neither call sleeps here */
	poll_wait(file, &p->readq, wait);
	poll_wait(file, &p->writeq, wait);

	mutex_lock(&p->lock);
	if (!kfifo_is_empty(&p->fifo))
		mask |= EPOLLIN | EPOLLRDNORM;
	if (!kfifo_is_full(&p->fifo))
		mask |= EPOLLOUT | EPOLLWRNORM;
	mutex_unlock(&p->lock);
	return mask;
}

static int pipe_drv_fasync(int fd, struct file *file, int on)
{
	return fasync_helper(fd, file, on, &to_pipe(file)->fasync);
}

static const struct file_operations pipe_fops = {
	.owner		= THIS_MODULE,
	.read		= pipe_drv_read,
	.write		= pipe_drv_write,
	.poll		= pipe_drv_poll,
	.fasync		= pipe_drv_fasync,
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
		init_waitqueue_head(&p->readq);
		init_waitqueue_head(&p->writeq);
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
MODULE_DESCRIPTION("Two tiny pipes with blocking I/O, poll and fasync");
