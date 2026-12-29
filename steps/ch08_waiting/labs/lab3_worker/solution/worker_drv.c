// SPDX-License-Identifier: GPL-2.0
/* Lab 08/3: /dev/worker hands requests to a kernel thread and waits for them. */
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

struct request {
	struct list_head node;
	struct completion done;
	struct kref ref;	/* one for the submitter, one for the queue */
	u32 input, work_ms;
	u32 result;		/* valid after done, if status is 0 */
	int status;
};

static LIST_HEAD(queue);
static DEFINE_MUTEX(queue_lock);	/* queue, accepting, queued */
static bool accepting;			/* false: nobody will serve a new request */
static unsigned int queued, busy;
static atomic_t live = ATOMIC_INIT(0);

static DECLARE_WAIT_QUEUE_HEAD(work_wq);
static struct task_struct *worker;
static DEFINE_MUTEX(ctl_lock);		/* worker: start and stop */

static void request_release(struct kref *ref)
{
	kfree(container_of(ref, struct request, ref));
	atomic_dec(&live);
}

static void request_put(struct request *req)
{
	kref_put(&req->ref, request_release);
}

/* Takes the oldest request off the queue, or returns NULL. */
static struct request *request_take(void)
{
	struct request *req;

	mutex_lock(&queue_lock);
	req = list_first_entry_or_null(&queue, struct request, node);
	if (req) {
		list_del(&req->node);
		queued--;
	}
	mutex_unlock(&queue_lock);
	return req;
}

/* The end of a request: tell the submitter, drop the queue's reference. */
static void request_finish(struct request *req, int status)
{
	req->status = status;
	complete(&req->done);
	request_put(req);
}

static int worker_fn(void *unused)
{
	struct request *req;

	while (!kthread_should_stop()) {
		wait_event_idle(work_wq, kthread_should_stop() ||
				!list_empty_careful(&queue));
		if (kthread_should_stop())
			break;
		req = request_take();
		if (!req)
			continue;

		WRITE_ONCE(busy, 1);
		/* "the job": takes work_ms, but kthread_stop() ends it early */
		wait_event_idle_timeout(work_wq, kthread_should_stop(),
					msecs_to_jiffies(req->work_ms));
		req->result = req->input * req->input;
		WRITE_ONCE(busy, 0);
		request_finish(req, kthread_should_stop() ? -ESHUTDOWN : 0);
	}
	return 0;
}

/* Called with ctl_lock held. */
static int worker_start(void)
{
	struct task_struct *t;

	if (worker)
		return 0;
	t = kthread_run(worker_fn, NULL, "lkd_worker");
	if (IS_ERR(t))
		return PTR_ERR(t);
	worker = t;

	mutex_lock(&queue_lock);
	accepting = true;
	mutex_unlock(&queue_lock);
	return 0;
}

/* Called with ctl_lock held. */
static void worker_stop(void)
{
	struct request *req;

	if (!worker)
		return;
	/* 1. no new requests */
	mutex_lock(&queue_lock);
	accepting = false;
	mutex_unlock(&queue_lock);
	/* 2. the thread leaves its loop; returns when it is gone */
	kthread_stop(worker);
	worker = NULL;
	/* 3. nobody takes requests any more: fail the ones that are left */
	while ((req = request_take()))
		request_finish(req, -ESHUTDOWN);
}

static int request_submit(struct work_args *args)
{
	struct request *req;
	long left;
	int ret = 0;

	if (args->work_ms > WORK_MS_MAX)
		return -EINVAL;
	req = kzalloc(sizeof(*req), GFP_KERNEL);
	if (!req)
		return -ENOMEM;
	atomic_inc(&live);
	kref_init(&req->ref);
	init_completion(&req->done);
	req->input = args->input;
	req->work_ms = args->work_ms;

	mutex_lock(&queue_lock);
	if (!accepting) {
		mutex_unlock(&queue_lock);
		request_put(req);
		return -ESHUTDOWN;
	}
	kref_get(&req->ref);	/* the queue's reference */
	list_add_tail(&req->node, &queue);
	queued++;
	mutex_unlock(&queue_lock);
	wake_up(&work_wq);

	if (args->timeout_ms) {
		left = msecs_to_jiffies(args->timeout_ms);
		left = wait_for_completion_interruptible_timeout(&req->done, left);
		if (left < 0)
			ret = left;	/* -ERESTARTSYS */
		else if (!left)
			ret = -ETIMEDOUT;
	} else {
		ret = wait_for_completion_interruptible(&req->done);
	}
	if (!ret) {
		ret = req->status;
		args->result = req->result;
	}
	request_put(req);	/* the worker may still hold the other one */
	return ret;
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
	case WORK_STOP:
	case WORK_START:
		ret = 0;
		if (mutex_lock_interruptible(&ctl_lock))
			return -ERESTARTSYS;
		if (cmd == WORK_STOP)
			worker_stop();
		else
			ret = worker_start();
		mutex_unlock(&ctl_lock);
		return ret;
	case WORK_STAT:
		mutex_lock(&queue_lock);
		stat.queued = queued;
		mutex_unlock(&queue_lock);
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
	int ret;

	mutex_lock(&ctl_lock);
	ret = worker_start();	/* before the device can be opened */
	mutex_unlock(&ctl_lock);
	if (ret)
		return ret;

	ret = misc_register(&worker_misc);
	if (ret) {
		mutex_lock(&ctl_lock);
		worker_stop();
		mutex_unlock(&ctl_lock);
	}
	return ret;
}

static void __exit worker_exit(void)
{
	/* no file is open (or we could not be here), so nobody is submitting */
	misc_deregister(&worker_misc);
	mutex_lock(&ctl_lock);
	worker_stop();		/* frees what timed-out submitters left behind */
	mutex_unlock(&ctl_lock);
}

module_init(worker_init);
module_exit(worker_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 08/3: completion and kernel threads");
