// SPDX-License-Identifier: GPL-2.0
/*
 * Recovering the controller. All of it happens in one work item, so there is
 * never a second reset next to it. The work runs after the state has left
 * LIVE: RESETTING (a request timed out) or DEAD (given up).
 */
#include <linux/blkdev.h>

#include "mynvme.h"

/* Stops the controller, honours what did complete, and starts it again. */
static void mynvme_restart_admin(struct mynvme_ctrl *ctrl)
{
	unsigned int i;

	/* admin commands must not be sent while the controller is down */
	mutex_lock(&ctrl->admin_lock);

	/* the device forgets all commands and does no more DMA */
	if (mynvme_ctrl_stop(ctrl))
		WRITE_ONCE(ctrl->state, MYNVME_DEAD);
	/* completions that arrived before the stop count */
	for (i = 0; i < ctrl->nr_io; i++) {
		if (!ctrl->io[i].polled)
			synchronize_irq(pci_irq_vector(ctrl->pdev,
						       ctrl->io[i].vector));
		mynvme_reap(&ctrl->io[i]);
	}

	if (READ_ONCE(ctrl->state) != MYNVME_DEAD) {
		pci_set_master(ctrl->pdev);
		mynvme_queue_init(&ctrl->admin);
		if (mynvme_ctrl_enable(ctrl)) {
			mynvme_ctrl_stop(ctrl);
			WRITE_ONCE(ctrl->state, MYNVME_DEAD);
		}
	}
	if (READ_ONCE(ctrl->state) == MYNVME_DEAD)
		ctrl->admin.dead = true;
	mutex_unlock(&ctrl->admin_lock);
}

void mynvme_reset_work(struct work_struct *work)
{
	struct mynvme_ctrl *ctrl = container_of(work, struct mynvme_ctrl,
						reset_work);
	struct device *dev = &ctrl->pdev->dev;
	bool live;

	/* no disk yet (probe is failing): nothing can be in flight */
	if (!ctrl->disk)
		return;

	/* no new request reaches queue_rq ... */
	blk_mq_quiesce_tagset(&ctrl->tagset);
	/* ... and no timeout handler looks at a request */
	blk_sync_queue(ctrl->disk->queue);

	mynvme_restart_admin(ctrl);
	/* fail or requeue the rest, before the queues are emptied */
	mynvme_reclaim_requests(ctrl);

	if (READ_ONCE(ctrl->state) != MYNVME_DEAD &&
	    mynvme_restart_io_queues(ctrl))
		mynvme_ctrl_kill(ctrl);

	live = cmpxchg(&ctrl->state, MYNVME_RESETTING, MYNVME_LIVE) ==
	       MYNVME_RESETTING;

	/* requeued requests go to queue_rq: to the device, or to an error */
	blk_mq_unquiesce_tagset(&ctrl->tagset);
	blk_mq_kick_requeue_list(ctrl->disk->queue);

	if (live) {
		atomic_inc(&ctrl->stats.resets);
		dev_info(dev, "reset done\n");
	} else {
		dev_err(dev, "controller is dead: all I/O fails from now on\n");
		/*
		 * New I/O is refused, dirty pages are given up. Only now: a
		 * file system told about it may wait for requests that sat
		 * in the quiesced queue.
		 */
		if (disk_live(ctrl->disk))
			blk_mark_disk_dead(ctrl->disk);
	}
}
