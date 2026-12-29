// SPDX-License-Identifier: GPL-2.0
/* One-shot and periodic timers of both kinds, and a safe teardown. Fill in the TODOs. */
#include <linux/hrtimer.h>
#include <linux/jiffies.h>
#include <linux/timer.h>
#include <linux/workqueue.h>

#include "tmlab.h"

/* TODO: your timers, the work item and the periods go here */

void tm_setup(void)
{
	/* TODO(1)-(5): initialise what each step needs */
}

void tm_timer_once(unsigned int ms)
{
	/* TODO(1): a timer_list that calls tm_fired() after ms milliseconds */
}

void tm_hr_once(unsigned int ms)
{
	/* TODO(2): the same with an hrtimer */
}

void tm_timer_periodic(unsigned int ms)
{
	/* TODO(3): every ms milliseconds, call tm_tick(expiry in jiffies) */
}

void tm_hr_periodic(unsigned int ms)
{
	/* TODO(4): every ms milliseconds, call tm_tick(expiry in ns) */
}

void tm_poll_start(unsigned int ms)
{
	/*
	 * TODO(5): after ms milliseconds call tm_poll_once(), which sleeps;
	 * when it has returned, wait ms again, and so on until rmmod.
	 */
}

void tm_teardown(void)
{
	/* TODO(1)-(5): nothing may run or be armed after this returns */
}
