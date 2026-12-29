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
	struct device *dev = &ctrl->pdev->dev;

	q->ctrl = ctrl;
	q->qid = qid;
	q->depth = depth;
	spin_lock_init(&q->lock);

	/* coherent: CPU and device see each other's writes without syncing */
	q->sq = dmam_alloc_coherent(dev, depth * sizeof(*q->sq), &q->sq_dma,
				    GFP_KERNEL);
	if (!q->sq)
		return -ENOMEM;
	q->cq = dmam_alloc_coherent(dev, depth * sizeof(*q->cq), &q->cq_dma,
				    GFP_KERNEL);
	if (!q->cq)
		return -ENOMEM;

	/* doorbells alternate: SQ0 tail, CQ0 head, SQ1 tail, CQ1 head, ... */
	q->sq_db = ctrl->bar + NVME_REG_DBS + 2 * qid * ctrl->db_stride;
	q->cq_db = q->sq_db + ctrl->db_stride;
	return 0;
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
