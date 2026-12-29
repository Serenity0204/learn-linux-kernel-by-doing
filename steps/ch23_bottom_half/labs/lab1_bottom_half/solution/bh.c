// SPDX-License-Identifier: GPL-2.0
/* The bottom half of the fake device, four ways. */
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
static struct workqueue_struct *ordered;
static struct delayed_work heartbeat;

static void bh_tasklet_fn(struct tasklet_struct *t)
{
	u32 seq;

	while (bh_pop(BH_ANY, &seq))
		bh_record(seq);
}

static void bh_work_fn(struct work_struct *w)
{
	u32 seq;

	while (bh_pop(BH_ANY, &seq)) {
		bh_store(seq);
		bh_record(seq);
	}
}

static void bh_bhwork_fn(struct work_struct *w)
{
	u32 seq;

	while (bh_pop(BH_ANY, &seq))
		bh_record(seq);
}

static void bh_channel_fn(struct work_struct *w)
{
	struct channel_work *cw = container_of(w, struct channel_work, work);
	u32 seq;

	while (bh_pop(cw->channel, &seq)) {
		bh_store(seq);
		bh_record(seq);
	}
}

static void bh_heartbeat_fn(struct work_struct *w)
{
	bh_beat();
	queue_delayed_work(system_percpu_wq, &heartbeat, BEAT_DELAY);
}

void bh_irq(u32 seq)
{
	switch (bh_mode) {
	case 1:
		tasklet_schedule(&tasklet);
		break;
	case 2:
		queue_work(system_percpu_wq, &work);
		break;
	case 3:
		queue_work(system_bh_wq, &bhwork);
		break;
	case 4:
		queue_work(ordered, &channel_work[seq % BH_CHANNELS].work);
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

	ordered = alloc_ordered_workqueue("bhlab", 0);
	if (!ordered)
		return -ENOMEM;
	queue_delayed_work(system_percpu_wq, &heartbeat, BEAT_DELAY);
	return 0;
}

void bh_teardown(void)
{
	int i;

	fake_irq_stop();	/* the source goes first */

	tasklet_kill(&tasklet);
	cancel_work_sync(&work);
	cancel_work_sync(&bhwork);
	for (i = 0; i < BH_CHANNELS; i++)
		cancel_work_sync(&channel_work[i].work);
	destroy_workqueue(ordered);
	cancel_delayed_work_sync(&heartbeat);
}
