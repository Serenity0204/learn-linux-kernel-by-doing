// SPDX-License-Identifier: GPL-2.0
/* I/O queues exist only once admin commands have told the controller. */
#include <linux/module.h>

#include "mynvme.h"

static unsigned int io_queues;
module_param(io_queues, uint, 0444);
MODULE_PARM_DESC(io_queues, "I/O queue pairs to use, 0: one per CPU");

/* Asks for "want" queue pairs; returns how many we may create. */
static int mynvme_set_queue_count(struct mynvme_ctrl *ctrl, unsigned int want)
{
	struct nvme_command cmd = {};
	u32 result;
	int ret;

	cmd.features.opcode = nvme_admin_set_features;
	cmd.features.fid = cpu_to_le32(NVME_FEAT_NUM_QUEUES);
	/* "number - 1" of SQs in bits 15:0, of CQs in bits 31:16 */
	cmd.features.dword11 = cpu_to_le32((want - 1) | (want - 1) << 16);
	ret = mynvme_admin_sync(ctrl, &cmd, &result);
	if (ret)
		return ret < 0 ? ret : -EIO;
	/* the answer may be more or less than we asked for */
	return min3(want, (result & 0xffff) + 1, (result >> 16) + 1);
}

static int mynvme_delete_queue(struct mynvme_ctrl *ctrl, u8 opcode, u16 qid)
{
	struct nvme_command cmd = {};

	cmd.delete_queue.opcode = opcode;
	cmd.delete_queue.qid = cpu_to_le16(qid);
	return mynvme_admin_sync(ctrl, &cmd, NULL);
}

/* The memory of q is allocated; this tells the controller where it is. */
static int mynvme_create_io_queue(struct mynvme_ctrl *ctrl,
				  struct mynvme_queue *q)
{
	struct nvme_command cmd = {};
	int ret;

	mynvme_queue_init(q);

	/* the CQ first: a SQ has to name an existing CQ */
	cmd.create_cq.opcode = nvme_admin_create_cq;
	cmd.create_cq.prp1 = cpu_to_le64(q->cq_dma);
	cmd.create_cq.cqid = cpu_to_le16(q->qid);
	cmd.create_cq.qsize = cpu_to_le16(q->depth - 1);
	cmd.create_cq.cq_flags = cpu_to_le16(NVME_QUEUE_PHYS_CONTIG |
					     NVME_CQ_IRQ_ENABLED);
	cmd.create_cq.irq_vector = cpu_to_le16(q->vector);
	ret = mynvme_admin_sync(ctrl, &cmd, NULL);
	if (ret)
		goto fail;

	memset(&cmd, 0, sizeof(cmd));
	cmd.create_sq.opcode = nvme_admin_create_sq;
	cmd.create_sq.prp1 = cpu_to_le64(q->sq_dma);
	cmd.create_sq.sqid = cpu_to_le16(q->qid);
	cmd.create_sq.qsize = cpu_to_le16(q->depth - 1);
	cmd.create_sq.sq_flags = cpu_to_le16(NVME_QUEUE_PHYS_CONTIG);
	cmd.create_sq.cqid = cpu_to_le16(q->qid);
	ret = mynvme_admin_sync(ctrl, &cmd, NULL);
	if (ret) {
		mynvme_delete_queue(ctrl, nvme_admin_delete_cq, q->qid);
		goto fail;
	}
	return 0;
fail:
	dev_err(&ctrl->pdev->dev, "cannot create I/O queue %u: %#x\n",
		q->qid, ret);
	return ret < 0 ? ret : -EIO;
}

/* Creates I/O queue qid = i + 1, interrupting through MSI-X vector i + 1. */
static int mynvme_start_queue(struct mynvme_ctrl *ctrl, unsigned int i)
{
	struct mynvme_queue *q = &ctrl->io[i];
	int ret;

	ret = mynvme_queue_alloc(ctrl, q, i + 1, MYNVME_IOQ_DEPTH);
	if (ret)
		return ret;
	q->vector = i + 1;	/* vector 0 belongs to the admin queue */
	ret = mynvme_create_io_queue(ctrl, q);
	if (ret)
		return ret;
	/* no I/O has been sent yet, so no interrupt can be lost here */
	snprintf(q->name, sizeof(q->name), "mynvme%dq%u", ctrl->instance,
		 q->qid);
	ret = request_irq(pci_irq_vector(ctrl->pdev, q->vector), mynvme_irq, 0,
			  q->name, q);
	if (ret) {
		mynvme_delete_queue(ctrl, nvme_admin_delete_sq, q->qid);
		mynvme_delete_queue(ctrl, nvme_admin_delete_cq, q->qid);
	}
	return ret;
}

int mynvme_setup_io_queues(struct mynvme_ctrl *ctrl)
{
	/* one vector before the spread ones, without an affinity of its own */
	struct irq_affinity affd = { .pre_vectors = 1 };
	unsigned int i, want;
	int ret, nvec;

	want = min_t(unsigned int, num_possible_cpus(), MYNVME_MAX_IOQ);
	if (io_queues)
		want = min(want, io_queues);
	ret = mynvme_set_queue_count(ctrl, want);
	if (ret < 0)
		return ret;
	want = ret;

	/*
	 * The admin vector plus one per queue; we may get fewer. The PCI core
	 * spreads the CPUs over the I/O vectors. devres does not free them.
	 */
	nvec = pci_alloc_irq_vectors_affinity(ctrl->pdev, 2, want + 1,
					      PCI_IRQ_MSIX | PCI_IRQ_AFFINITY,
					      &affd);
	if (nvec < 0)
		return nvec;

	for (i = 0; i < nvec - 1; i++) {
		ret = mynvme_start_queue(ctrl, i);
		if (ret) {
			mynvme_remove_io_queues(ctrl);
			return ret;
		}
		ctrl->nr_io++;
	}
	dev_info(&ctrl->pdev->dev, "%u I/O queues\n", ctrl->nr_io);
	return 0;
}

/*
 * After a reset the controller has forgotten its queues. Memory, vectors and
 * interrupt handlers are still ours: only tell it again. The number of queues
 * cannot change, blk-mq has one hctx for each.
 */
int mynvme_restart_io_queues(struct mynvme_ctrl *ctrl)
{
	unsigned int i;
	int ret;

	ret = mynvme_set_queue_count(ctrl, ctrl->nr_io);
	if (ret < 0)
		return ret;
	if (ret < ctrl->nr_io)
		return -EIO;
	for (i = 0; i < ctrl->nr_io; i++) {
		ret = mynvme_create_io_queue(ctrl, &ctrl->io[i]);
		if (ret)
			return ret;
	}
	return 0;
}

void mynvme_remove_io_queues(struct mynvme_ctrl *ctrl)
{
	while (ctrl->nr_io) {
		struct mynvme_queue *q = &ctrl->io[--ctrl->nr_io];

		/* the SQ first, the reverse of creation */
		if (!mynvme_delete_queue(ctrl, nvme_admin_delete_sq, q->qid))
			mynvme_delete_queue(ctrl, nvme_admin_delete_cq,
					    q->qid);
		/* waits for a running handler */
		free_irq(pci_irq_vector(ctrl->pdev, q->vector), q);
	}
	pci_free_irq_vectors(ctrl->pdev);
}
