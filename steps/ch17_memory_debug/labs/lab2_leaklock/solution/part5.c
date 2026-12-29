// SPDX-License-Identifier: GPL-2.0
/* A periodic hardware timer counts events; a reader collects the total. */
#include <linux/completion.h>
#include <linux/hrtimer.h>
#include <linux/spinlock.h>

#include "lab.h"

static DEFINE_SPINLOCK(stats_lock);	/* protects pending and total */
static u32 pending, total;
static struct hrtimer tick;
static DECLARE_COMPLETION(ticked);

/* Runs in hard interrupt context. */
static enum hrtimer_restart tick_fn(struct hrtimer *t)
{
	spin_lock(&stats_lock);
	pending++;
	spin_unlock(&stats_lock);
	complete(&ticked);
	return HRTIMER_NORESTART;
}

/* Runs in process context. */
static noinline u32 stats_collect(void)
{
	unsigned long flags;
	u32 ret;

	/* the timer callback is a hard interrupt: mask interrupts */
	spin_lock_irqsave(&stats_lock, flags);
	total += pending;
	pending = 0;
	ret = total;
	spin_unlock_irqrestore(&stats_lock, flags);
	return ret;
}

int part5_run(void)
{
	hrtimer_setup(&tick, tick_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	hrtimer_start(&tick, ms_to_ktime(1), HRTIMER_MODE_REL);
	wait_for_completion(&ticked);
	return stats_collect() == 1 ? 0 : -EIO;
}

void part5_exit(void)
{
	hrtimer_cancel(&tick);
}
