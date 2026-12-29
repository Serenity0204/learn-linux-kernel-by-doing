// SPDX-License-Identifier: GPL-2.0
/*
 * A fake device: an hrtimer that fires in hard interrupt context and puts
 * one item into one of four channels each time. Do not change this file.
 */
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/kfifo.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/preempt.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>

#include "bhlab.h"

#define PERIOD_NS	(200 * NSEC_PER_USEC)

static int mode = 1;
module_param(mode, int, 0444);
MODULE_PARM_DESC(mode, "1 tasklet, 2 work, 3 BH work, 4 ordered workqueue");

static DEFINE_KFIFO(fifo0, u32, 1024);
static DEFINE_KFIFO(fifo1, u32, 1024);
static DEFINE_KFIFO(fifo2, u32, 1024);
static DEFINE_KFIFO(fifo3, u32, 1024);

static struct hrtimer irq_timer;
static atomic_t left, irqs, processed, in_hard, in_soft, in_thread;
static atomic_t other_cpu, running, max_running, beats;
static int irq_cpu = -1;
static u32 next_seq;
static DEFINE_MUTEX(store_lock);
static struct proc_dir_entry *proc;

/* each channel has one producer (the interrupt) and one consumer */
static bool pop_one(int channel, u32 *seq)
{
	switch (channel) {
	case 0:
		return kfifo_get(&fifo0, seq);
	case 1:
		return kfifo_get(&fifo1, seq);
	case 2:
		return kfifo_get(&fifo2, seq);
	default:
		return kfifo_get(&fifo3, seq);
	}
}

bool bh_pop(int channel, u32 *seq)
{
	int i;

	if (channel != BH_ANY)
		return pop_one(channel, seq);
	for (i = 0; i < BH_CHANNELS; i++)
		if (pop_one(i, seq))
			return true;
	return false;
}

static void push(u32 seq)
{
	switch (seq % BH_CHANNELS) {
	case 0:
		kfifo_put(&fifo0, seq);
		break;
	case 1:
		kfifo_put(&fifo1, seq);
		break;
	case 2:
		kfifo_put(&fifo2, seq);
		break;
	default:
		kfifo_put(&fifo3, seq);
		break;
	}
}

void bh_record(u32 seq)
{
	atomic_inc(&processed);
	if (in_hardirq())
		atomic_inc(&in_hard);
	else if (in_serving_softirq())
		atomic_inc(&in_soft);
	else
		atomic_inc(&in_thread);
	if (raw_smp_processor_id() != READ_ONCE(irq_cpu))
		atomic_inc(&other_cpu);
}

void bh_store(u32 seq)
{
	int now = atomic_inc_return(&running);
	int old = atomic_read(&max_running);

	while (now > old && !atomic_try_cmpxchg(&max_running, &old, now))
		;
	msleep(1);
	mutex_lock(&store_lock);	/* the "slow bus" */
	mutex_unlock(&store_lock);
	atomic_dec(&running);
}

void bh_beat(void)
{
	atomic_inc(&beats);
	msleep(5);
}

static enum hrtimer_restart fake_irq(struct hrtimer *t)
{
	u32 seq;

	if (atomic_dec_if_positive(&left) < 0)
		return HRTIMER_NORESTART;
	seq = next_seq++;
	WRITE_ONCE(irq_cpu, raw_smp_processor_id());
	atomic_inc(&irqs);
	push(seq);
	bh_irq(seq);
	if (!atomic_read(&left))
		return HRTIMER_NORESTART;
	hrtimer_forward_now(t, ns_to_ktime(PERIOD_NS));
	return HRTIMER_RESTART;
}

void fake_irq_stop(void)
{
	atomic_set(&left, 0);
	hrtimer_cancel(&irq_timer);
}

static int bhlab_show(struct seq_file *m, void *v)
{
	seq_printf(m, "irqs %d\n", atomic_read(&irqs));
	seq_printf(m, "processed %d\n", atomic_read(&processed));
	seq_printf(m, "in_hardirq %d\n", atomic_read(&in_hard));
	seq_printf(m, "in_softirq %d\n", atomic_read(&in_soft));
	seq_printf(m, "in_task %d\n", atomic_read(&in_thread));
	seq_printf(m, "other_cpu %d\n", atomic_read(&other_cpu));
	seq_printf(m, "max_running %d\n", atomic_read(&max_running));
	seq_printf(m, "beats %d\n", atomic_read(&beats));
	return 0;
}

/* echo 200 > /proc/bhlab : 200 interrupts, one every 200 us */
static ssize_t bhlab_write(struct file *file, const char __user *buf,
			   size_t len, loff_t *off)
{
	unsigned int n;
	int ret;

	ret = kstrtouint_from_user(buf, len, 0, &n);
	if (ret)
		return ret;
	if (n > 2000)
		return -EINVAL;
	atomic_set(&left, n);
	hrtimer_start(&irq_timer, ns_to_ktime(PERIOD_NS),
		      HRTIMER_MODE_REL_HARD);
	return len;
}

static int bhlab_open(struct inode *inode, struct file *file)
{
	return single_open(file, bhlab_show, NULL);
}

static const struct proc_ops bhlab_ops = {
	.proc_open = bhlab_open,
	.proc_read = seq_read,
	.proc_write = bhlab_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static int __init bhlab_init(void)
{
	int ret;

	hrtimer_setup(&irq_timer, fake_irq, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL_HARD);
	ret = bh_setup(mode);
	if (ret)
		return ret;
	proc = proc_create("bhlab", 0600, NULL, &bhlab_ops);
	if (!proc) {
		bh_teardown();
		return -ENOMEM;
	}
	return 0;
}

static void __exit bhlab_exit(void)
{
	proc_remove(proc);	/* no new bursts */
	bh_teardown();
}

module_init(bhlab_init);
module_exit(bhlab_exit);
MODULE_DESCRIPTION("one job, four kinds of bottom half");
MODULE_LICENSE("GPL");
