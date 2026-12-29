// SPDX-License-Identifier: GPL-2.0
/* One-shot and periodic timers of both kinds, and a safe teardown. */
#include <linux/hrtimer.h>
#include <linux/jiffies.h>
#include <linux/timer.h>
#include <linux/workqueue.h>

#include "tmlab.h"

static struct timer_list once, periodic, poll_timer;
static struct hrtimer hr_once, hr_periodic;
static struct work_struct poll_work;
static unsigned long periodic_jiffies, poll_jiffies;
static ktime_t hr_period;

static void once_fn(struct timer_list *t)
{
	tm_fired();
}

static enum hrtimer_restart hr_once_fn(struct hrtimer *t)
{
	tm_fired();
	return HRTIMER_NORESTART;
}

static void periodic_fn(struct timer_list *t)
{
	/* count from the old expiry, not from now: no drift */
	if (tm_tick(t->expires))
		mod_timer(t, t->expires + periodic_jiffies);
}

static enum hrtimer_restart hr_periodic_fn(struct hrtimer *t)
{
	if (!tm_tick(ktime_to_ns(hrtimer_get_expires(t))))
		return HRTIMER_NORESTART;
	hrtimer_forward_now(t, hr_period);
	return HRTIMER_RESTART;
}

/* a timer callback must not sleep, so it only hands over to the work */
static void poll_timer_fn(struct timer_list *t)
{
	schedule_work(&poll_work);
}

static void poll_work_fn(struct work_struct *w)
{
	tm_poll_once();
	mod_timer(&poll_timer, jiffies + poll_jiffies);
}

void tm_setup(void)
{
	timer_setup(&once, once_fn, 0);
	timer_setup(&periodic, periodic_fn, 0);
	timer_setup(&poll_timer, poll_timer_fn, 0);
	hrtimer_setup(&hr_once, hr_once_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	hrtimer_setup(&hr_periodic, hr_periodic_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL);
	INIT_WORK(&poll_work, poll_work_fn);
}

void tm_timer_once(unsigned int ms)
{
	mod_timer(&once, jiffies + msecs_to_jiffies(ms));
}

void tm_hr_once(unsigned int ms)
{
	hrtimer_start(&hr_once, ms_to_ktime(ms), HRTIMER_MODE_REL);
}

void tm_timer_periodic(unsigned int ms)
{
	periodic_jiffies = msecs_to_jiffies(ms);
	mod_timer(&periodic, jiffies + periodic_jiffies);
}

void tm_hr_periodic(unsigned int ms)
{
	hr_period = ms_to_ktime(ms);
	hrtimer_start(&hr_periodic, hr_period, HRTIMER_MODE_REL);
}

void tm_poll_start(unsigned int ms)
{
	poll_jiffies = msecs_to_jiffies(ms);
	mod_timer(&poll_timer, jiffies + poll_jiffies);
}

void tm_teardown(void)
{
	timer_shutdown_sync(&once);
	timer_shutdown_sync(&periodic);
	hrtimer_cancel(&hr_once);
	hrtimer_cancel(&hr_periodic);

	/*
	 * The work re-arms the timer and the timer queues the work.
	 * Shut the timer for good first, then cancel the work.
	 */
	timer_shutdown_sync(&poll_timer);
	cancel_work_sync(&poll_work);
}
