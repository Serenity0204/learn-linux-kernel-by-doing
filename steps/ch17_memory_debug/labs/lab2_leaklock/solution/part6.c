// SPDX-License-Identifier: GPL-2.0
/* A timer changes a setting that process context protects with a mutex. */
#include <linux/delay.h>
#include <linux/timer.h>
#include <linux/workqueue.h>

#include "lab.h"

DEFINE_MUTEX(config_lock);	/* protects rate */
static int rate = 100;
static struct timer_list reload_timer;

/* Runs in process context, so it may sleep. */
static void reload_work_fn(struct work_struct *work)
{
	mutex_lock(&config_lock);
	rate = 200;
	mutex_unlock(&config_lock);
}

static DECLARE_WORK(reload_work, reload_work_fn);

/* Runs in softirq context: only hand the job over. */
static void reload_fn(struct timer_list *t)
{
	schedule_work(&reload_work);
}

int part6_run(bool contended)
{
	int now;

	timer_setup(&reload_timer, reload_fn, 0);
	if (contended)
		mutex_lock(&config_lock);
	mod_timer(&reload_timer, jiffies + 1);
	msleep(100);
	if (contended) {
		/* the timer has fired, but somebody else holds the lock */
		mutex_unlock(&config_lock);
		msleep(100);
	}
	mutex_lock(&config_lock);
	now = rate;
	mutex_unlock(&config_lock);
	return now == 200 ? 0 : -EIO;
}

void part6_exit(void)
{
	/* first the timer, which queues the work, then the work */
	timer_shutdown_sync(&reload_timer);
	cancel_work_sync(&reload_work);
}
