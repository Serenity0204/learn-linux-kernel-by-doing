// SPDX-License-Identifier: GPL-2.0
/* The block device: requests from blk-mq become NVMe commands. */
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/dma-mapping.h>

#include "mynvme.h"

/*
 * TODO(8): .timeout, abort, mynvme_reclaim_requests(), the fault injection hooks
 * TODO(9): polled queues (.poll, HCTX_TYPE_POLL) and the tracepoints
 * TODO(10): count what recovery does; FUA
 */

/* What we keep with every request; blk-mq allocates it (cmd_size). */
struct mynvme_iod {
	int nents;		/* entries of sg that are mapped, 0: none */
	__le64 *list;		/* PRP list, if one was needed */
	dma_addr_t list_dma;
	u16 status;		/* from the completion */
	struct scatterlist sg[MYNVME_MAX_SEGS];
};

/*
 * TODO(6): map and unmap the data of a request; queue_rq; complete;
 * init_hctx; then the blk_mq_ops and the block_device_operations.
 * TODO(7): .map_queues: which hardware queue a CPU uses
 */

irqreturn_t mynvme_irq(int irq, void *data)
{
	/* TODO(6): take the new entries out of the CQ, complete the requests */
	return IRQ_NONE;
}

int mynvme_disk_add(struct mynvme_ctrl *ctrl)
{
	/* TODO(6): tag set, queue limits, gendisk */
	return 0;	/* no disk yet */
}

void mynvme_disk_remove(struct mynvme_ctrl *ctrl)
{
	/* TODO(6): the reverse of mynvme_disk_add(), except the tag set */
}
