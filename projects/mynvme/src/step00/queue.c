// SPDX-License-Identifier: GPL-2.0
/* Queue pairs. The same code serves the admin queue and the I/O queues. */
#include "mynvme.h"
#include "regs.h"

/* TODO(8): mynvme_queue_init() runs again after a reset: take q->cq_lock there */

/* TODO(6): mynvme_queue_alloc() also initialises q->cq_lock */

/* Memory and doorbell addresses; done once per queue. */
int mynvme_queue_alloc(struct mynvme_ctrl *ctrl, struct mynvme_queue *q,
		       u16 qid, u16 depth)
{
	/*
	 * TODO(2): remember ctrl, qid and depth, initialise the lock, allocate
	 * SQ and CQ (dmam_alloc_coherent), find the two doorbells.
	 */
	return -EOPNOTSUPP;
}

/* Back to the state the controller expects after it was enabled. */
void mynvme_queue_init(struct mynvme_queue *q)
{
	/* TODO(3): head, tail, phase, and an empty CQ */
}

/*
 * Copies one command into the SQ and tells the device. The caller makes sure
 * that the queue is not full.
 */
void mynvme_submit(struct mynvme_queue *q, const struct nvme_command *cmd)
{
	/* TODO(3): copy to sq[sq_tail], advance, ring with mynvme_ring_sq */
}

/*
 * Takes one completion out of the CQ, if the device has posted one. Callers
 * must not run this on the same queue at the same time.
 */
bool mynvme_poll_cqe(struct mynvme_queue *q, struct nvme_completion *cqe)
{
	/*
	 * TODO(3): check the phase bit, dma_rmb(), copy the entry, advance
	 * the head (and the phase), ring with mynvme_ring_cq
	 */
	return false;
}
