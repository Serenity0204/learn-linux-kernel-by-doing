// SPDX-License-Identifier: GPL-2.0
/* Queue pairs. The same code serves the admin queue and the I/O queues. */
#include "mynvme.h"
#include "regs.h"

/* Memory and doorbell addresses; done once per queue. */
int mynvme_queue_alloc(struct mynvme_ctrl *ctrl, struct mynvme_queue *q,
		       u16 qid, u16 depth)
{
	struct device *dev = &ctrl->pdev->dev;

	q->ctrl = ctrl;
	q->qid = qid;
	q->depth = depth;
	spin_lock_init(&q->lock);
	spin_lock_init(&q->cq_lock);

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
	unsigned long flags;

	/* after a reset, a late interrupt may still look at the CQ */
	spin_lock_irqsave(&q->cq_lock, flags);
	q->sq_tail = 0;
	q->cq_head = 0;
	q->phase = 1;
	q->next_cid = 0;
	q->dead = false;
	/* entries left from before a reset would look new */
	memset(q->cq, 0, q->depth * sizeof(*q->cq));
	spin_unlock_irqrestore(&q->cq_lock, flags);
}

/*
 * Copies one command into the SQ and tells the device. The caller makes sure
 * that the queue is not full.
 */
void mynvme_submit(struct mynvme_queue *q, const struct nvme_command *cmd)
{
	unsigned long flags;

	spin_lock_irqsave(&q->lock, flags);
	memcpy(&q->sq[q->sq_tail], cmd, sizeof(*cmd));
	if (++q->sq_tail == q->depth)
		q->sq_tail = 0;
	/* writel() makes the entry visible to the device before the doorbell */
	mynvme_ring_sq(q, q->sq_tail);
	spin_unlock_irqrestore(&q->lock, flags);
}

/*
 * Takes one completion out of the CQ, if the device has posted one. Callers
 * must not run this on the same queue at the same time.
 */
bool mynvme_poll_cqe(struct mynvme_queue *q, struct nvme_completion *cqe)
{
	struct nvme_completion *slot = &q->cq[q->cq_head];

	/* bit 0 of status is the phase; READ_ONCE: the device writes it */
	if ((le16_to_cpu(READ_ONCE(slot->status)) & 1) != q->phase)
		return false;
	/* read the rest of the entry only after we have seen the phase */
	dma_rmb();
	*cqe = *slot;

	if (++q->cq_head == q->depth) {
		q->cq_head = 0;
		q->phase ^= 1;
	}
	mynvme_ring_cq(q, q->cq_head);
	return true;
}
