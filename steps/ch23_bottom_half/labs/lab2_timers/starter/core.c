// SPDX-License-Identifier: GPL-2.0
/* /proc/tmlab: takes commands and writes down what the timers did. Do not change. */
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/preempt.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>

#include "tmlab.h"

static u64 armed_at, asked_ns;
static atomic_t fired, ticks, polls, busy;
static s64 late_ns;
static const char *ctx = "none";
static u64 period, first_expiry, drift;	/* jiffies or ns */
static unsigned int ticks_wanted;
static bool in_hrtimer;
static struct proc_dir_entry *proc;

static const char *context(void)
{
	if (in_hardirq())
		return "hardirq";
	return in_serving_softirq() ? "softirq" : "task";
}

void tm_fired(void)
{
	late_ns = ktime_get_ns() - armed_at - asked_ns;
	ctx = context();
	atomic_inc_return_release(&fired);
}

bool tm_tick(u64 expiry)
{
	int n = atomic_read(&ticks);

	if (n >= ticks_wanted)
		return false;
	if (!n)
		first_expiry = expiry;
	else if (in_hrtimer)
		/* late periods may be skipped, but the phase must stay */
		div64_u64_rem(expiry - first_expiry, period, &drift);
	else
		drift = expiry - first_expiry - (u64)n * period;
	ctx = context();
	return atomic_inc_return(&ticks) < ticks_wanted;
}

void tm_poll_once(void)
{
	atomic_set(&busy, 1);
	msleep(200);
	atomic_inc(&polls);
	atomic_set(&busy, 0);
}

static int tmlab_show(struct seq_file *m, void *v)
{
	seq_printf(m, "fired %d\n", atomic_read_acquire(&fired));
	seq_printf(m, "late_us %lld\n", div_s64(late_ns, 1000));
	seq_printf(m, "ctx %s\n", ctx);
	seq_printf(m, "ticks %d\n", atomic_read(&ticks));
	seq_printf(m, "drift %llu\n", drift);
	seq_printf(m, "polls %d\n", atomic_read(&polls));
	seq_printf(m, "busy %d\n", atomic_read(&busy));
	return 0;
}

/*
 * timer MS | hr MS          one-shot
 * ptimer MS N | phr MS N    N periods
 * poll MS                   timer -> work -> timer ...
 */
static ssize_t tmlab_write(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *off)
{
	char buf[32], cmd[8];
	unsigned int ms, n = 0;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';
	if (sscanf(buf, "%7s %u %u", cmd, &ms, &n) < 2 || !ms || ms > 10000)
		return -EINVAL;

	if (!strcmp(cmd, "poll")) {
		tm_poll_start(ms);
		return len;
	}
	asked_ns = (u64)ms * NSEC_PER_MSEC;
	ticks_wanted = n;
	in_hrtimer = !strcmp(cmd, "phr");
	atomic_set(&ticks, 0);
	drift = 0;
	armed_at = ktime_get_ns();
	if (!strcmp(cmd, "timer")) {
		tm_timer_once(ms);
	} else if (!strcmp(cmd, "hr")) {
		tm_hr_once(ms);
	} else if (!strcmp(cmd, "ptimer")) {
		period = msecs_to_jiffies(ms);
		tm_timer_periodic(ms);
	} else if (!strcmp(cmd, "phr")) {
		period = asked_ns;
		tm_hr_periodic(ms);
	} else {
		return -EINVAL;
	}
	return len;
}

static int tmlab_open(struct inode *inode, struct file *file)
{
	return single_open(file, tmlab_show, NULL);
}

static const struct proc_ops tmlab_ops = {
	.proc_open = tmlab_open,
	.proc_read = seq_read,
	.proc_write = tmlab_write,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};

static int __init tmlab_init(void)
{
	tm_setup();
	proc = proc_create("tmlab", 0600, NULL, &tmlab_ops);
	if (!proc) {
		tm_teardown();
		return -ENOMEM;
	}
	return 0;
}

static void __exit tmlab_exit(void)
{
	proc_remove(proc);	/* no new commands */
	tm_teardown();
}

module_init(tmlab_init);
module_exit(tmlab_exit);
MODULE_DESCRIPTION("timer wheel and hrtimer");
MODULE_LICENSE("GPL");
