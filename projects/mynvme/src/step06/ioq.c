// SPDX-License-Identifier: GPL-2.0
/* I/O queues exist only once admin commands have told the controller. */
/* TODO(7): one queue pair and one vector per CPU, not just one */
#include "mynvme.h"

/*
 * TODO(8): mynvme_restart_io_queues(): create the queues again after a reset
 * TODO(9): module parameter poll_queues: queue pairs without interrupts
 */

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

int mynvme_setup_io_queues(struct mynvme_ctrl *ctrl)
{
	struct pci_dev *pdev = ctrl->pdev;
	struct mynvme_queue *q = &ctrl->io[0];
	int ret;

	ret = mynvme_set_queue_count(ctrl, 1);
	if (ret < 0)
		return ret;
	/* one MSI-X vector; devres does not free these two for us */
	ret = pci_alloc_irq_vectors(pdev, 1, 1, PCI_IRQ_MSIX);
	if (ret < 0)
		return ret;

	ret = mynvme_queue_alloc(ctrl, q, 1, MYNVME_IOQ_DEPTH);
	if (ret)
		goto err_vectors;
	q->vector = 0;
	ret = mynvme_create_io_queue(ctrl, q);
	if (ret)
		goto err_vectors;
	/* no I/O has been sent yet, so no interrupt can be lost here */
	snprintf(q->name, sizeof(q->name), "mynvme%dq%u", ctrl->instance,
		 q->qid);
	ret = request_irq(pci_irq_vector(pdev, q->vector), mynvme_irq, 0,
			  q->name, q);
	if (ret)
		goto err_queue;
	ctrl->nr_io = 1;
	return 0;

err_queue:
	mynvme_delete_queue(ctrl, nvme_admin_delete_sq, q->qid);
	mynvme_delete_queue(ctrl, nvme_admin_delete_cq, q->qid);
err_vectors:
	pci_free_irq_vectors(pdev);
	return ret;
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
