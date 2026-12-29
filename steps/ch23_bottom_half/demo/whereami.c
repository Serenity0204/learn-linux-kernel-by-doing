// SPDX-License-Identifier: GPL-2.0
/*
 * whereami: run one function through every deferred mechanism and print
 * in which context it runs.
 */
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/timer.h>
#include <linux/workqueue.h>

static struct hrtimer hard_hr, soft_hr;
static struct timer_list wheel_timer;
static struct tasklet_struct tasklet;
static struct work_struct bh_work, thread_work;
static struct delayed_work late_work;

static void report(const char *who)
{
	const char *ctx = in_hardirq() ? "hardirq" :
			  in_serving_softirq() ? "softirq" : "task";

	pr_info("%-13s %-8s cpu%d  %-16s %s\n", who, ctx, raw_smp_processor_id(),
		current->comm, preemptible() ? "may sleep" : "must not sleep");
}

static void tasklet_fn(struct tasklet_struct *t)
{
	report("tasklet");
}

static void bh_work_fn(struct work_struct *w)
{
	report("bh work");
}

static void thread_work_fn(struct work_struct *w)
{
	report("work");
}

static void late_work_fn(struct work_struct *w)
{
	report("delayed work");
}

static void wheel_fn(struct timer_list *t)
{
	report("timer_list");
}

static enum hrtimer_restart soft_hr_fn(struct hrtimer *t)
{
	report("soft hrtimer");
	return HRTIMER_NORESTART;
}

/* pretends to be an interrupt handler and hands the rest over */
static enum hrtimer_restart hard_hr_fn(struct hrtimer *t)
{
	report("hard hrtimer");
	tasklet_schedule(&tasklet);
	queue_work(system_bh_wq, &bh_work);
	schedule_work(&thread_work);
	return HRTIMER_NORESTART;
}

static int __init whereami_init(void)
{
	tasklet_setup(&tasklet, tasklet_fn);
	INIT_WORK(&bh_work, bh_work_fn);
	INIT_WORK(&thread_work, thread_work_fn);
	INIT_DELAYED_WORK(&late_work, late_work_fn);
	timer_setup(&wheel_timer, wheel_fn, 0);
	hrtimer_setup(&hard_hr, hard_hr_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL_HARD);
	hrtimer_setup(&soft_hr, soft_hr_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);

	hrtimer_start(&hard_hr, ms_to_ktime(1), HRTIMER_MODE_REL_HARD);
	msleep(20);
	hrtimer_start(&soft_hr, ms_to_ktime(1), HRTIMER_MODE_REL_SOFT);
	msleep(20);
	mod_timer(&wheel_timer, jiffies + 1);
	msleep(20);
	schedule_delayed_work(&late_work, msecs_to_jiffies(10));
	msleep(40);
	return 0;
}

static void __exit whereami_exit(void)
{
	/* the sources first, then what they queue */
	hrtimer_cancel(&hard_hr);
	hrtimer_cancel(&soft_hr);
	timer_shutdown_sync(&wheel_timer);
	tasklet_kill(&tasklet);
	cancel_work_sync(&bh_work);
	cancel_work_sync(&thread_work);
	cancel_delayed_work_sync(&late_work);
}

module_init(whereami_init);
module_exit(whereami_exit);
MODULE_DESCRIPTION("prints the context of every deferred mechanism");
MODULE_LICENSE("GPL");
