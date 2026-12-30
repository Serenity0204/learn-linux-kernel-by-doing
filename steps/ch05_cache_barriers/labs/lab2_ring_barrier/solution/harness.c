// SPDX-License-Identifier: GPL-2.0
/*
 * Test bench: one producer thread and one consumer thread, on two CPUs,
 * push messages through the ring for "ms" milliseconds. Nothing to change here.
 */
#include <linux/completion.h>
#include <linux/err.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/sched.h>
#include <linux/slab.h>
#include "ring.h"

static unsigned int ms = 3000;
module_param(ms, uint, 0444);
MODULE_PARM_DESC(ms, "how long the two threads run, in milliseconds");

static struct ring *ring;
static DECLARE_COMPLETION(producer_done);
static DECLARE_COMPLETION(consumer_done);
static unsigned long end;
static u64 sent;		/* written by the producer before it completes */
static u64 received, bad;	/* written by the consumer before it completes */

static int producer(void *unused)
{
	u64 seq = 0;

	while (time_before(jiffies, end)) {
		if (ring_push(ring, seq))
			seq++;
		else
			cpu_relax();
		cond_resched();
	}
	sent = seq;
	/* not complete() and return: rmmod may free this code right after */
	kthread_complete_and_exit(&producer_done, 0);
}

static int consumer(void *unused)
{
	u64 next = 0, errors = 0;
	struct msg m;

	while (time_before(jiffies, end)) {
		if (ring_pop(ring, &m)) {
			if (m.seq != next || m.check != ~next)
				errors++;
			next++;
		} else {
			cpu_relax();
		}
		cond_resched();
	}
	received = next;
	bad = errors;
	kthread_complete_and_exit(&consumer_done, 0);
}

static int start(int (*fn)(void *), int cpu, const char *name)
{
	struct task_struct *t = kthread_create(fn, NULL, "%s", name);

	if (IS_ERR(t))
		return PTR_ERR(t);
	kthread_bind(t, cpu);
	wake_up_process(t);
	return 0;
}

static int __init lkdring_init(void)
{
	int ret;

	if (num_online_cpus() < 2) {
		pr_err("lkdring: needs two CPUs\n");
		return -ENODEV;
	}
	ring = kzalloc(sizeof(*ring), GFP_KERNEL);
	if (!ring)
		return -ENOMEM;

	end = jiffies + msecs_to_jiffies(ms);
	ret = start(consumer, 1, "lkdring-cons");
	if (ret)
		goto err;
	ret = start(producer, 0, "lkdring-prod");
	if (ret) {
		wait_for_completion(&consumer_done);
		goto err;
	}
	wait_for_completion(&producer_done);
	wait_for_completion(&consumer_done);
	pr_info("lkdring: %llu messages sent, %llu received, %llu bad\n",
		sent, received, bad);
	return 0;
err:
	kfree(ring);
	return ret;
}

static void __exit lkdring_exit(void)
{
	kfree(ring);
}

module_init(lkdring_init);
module_exit(lkdring_exit);
MODULE_DESCRIPTION("A lock-free ring with missing barriers, for KCSAN");
MODULE_LICENSE("GPL");
