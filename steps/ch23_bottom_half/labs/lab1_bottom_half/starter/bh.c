// SPDX-License-Identifier: GPL-2.0
/*
 * The bottom half of the fake device, four ways. Fill in the TODOs.
 * Keep the function names: the tests look for them in the trace.
 */
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/workqueue.h>

#include "bhlab.h"

#define BEAT_DELAY	msecs_to_jiffies(10)

struct channel_work {
	struct work_struct work;
	int channel;
};

static int bh_mode;
static struct tasklet_struct tasklet;
static struct work_struct work, bhwork;
static struct channel_work channel_work[BH_CHANNELS];
static struct workqueue_struct * __maybe_unused ordered;
static struct delayed_work heartbeat;

static void bh_tasklet_fn(struct tasklet_struct *t)
{
	/* TODO(1): take every item with bh_pop() and bh_record() it */
}

static void bh_work_fn(struct work_struct *w)
{
	/* TODO(2): like the tasklet, but store each item with bh_store() */
}

static void bh_bhwork_fn(struct work_struct *w)
{
	/* TODO(3): the job of the tasklet, as a BH work item */
}

static void bh_channel_fn(struct work_struct *w)
{
	/* TODO(4): find your channel, then store and record its items */
}

static void bh_heartbeat_fn(struct work_struct *w)
{
	bh_beat();
	/* TODO(5): the heartbeat must come again after BEAT_DELAY */
}

void bh_irq(u32 seq)
{
	switch (bh_mode) {
	case 1:
		/* TODO(1): make the tasklet run */
		break;
	case 2:
		/* TODO(2): queue "work" on a system workqueue */
		break;
	case 3:
		/* TODO(3): queue "bhwork" on the system BH workqueue */
		break;
	case 4:
		/* TODO(4): queue the channel's work on your ordered queue */
		break;
	}
}

int bh_setup(int mode)
{
	int i;

	bh_mode = mode;
	tasklet_setup(&tasklet, bh_tasklet_fn);
	INIT_WORK(&work, bh_work_fn);
	INIT_WORK(&bhwork, bh_bhwork_fn);
	for (i = 0; i < BH_CHANNELS; i++) {
		INIT_WORK(&channel_work[i].work, bh_channel_fn);
		channel_work[i].channel = i;
	}
	INIT_DELAYED_WORK(&heartbeat, bh_heartbeat_fn);

	/* TODO(4): create "ordered", an ordered workqueue */
	/* TODO(5): start the heartbeat */
	return 0;
}

void bh_teardown(void)
{
	int __maybe_unused i;

	fake_irq_stop();	/* the source goes first */

	/* TODO(1): the tasklet must not run or be queued after this */
	/* TODO(2): the same for "work" */
	/* TODO(3): and for "bhwork" */
	/* TODO(4): the channel works, then the queue itself */
	/* TODO(5): the heartbeat queues itself: which call copes with that? */
}
