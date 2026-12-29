// SPDX-License-Identifier: GPL-2.0
/* Stopping and starting the controller: the CC / CSTS handshake. */
#include <linux/iopoll.h>

#include "mynvme.h"
#include "regs.h"

/* Waits until CSTS.RDY is what we asked for. */
static int mynvme_wait_ready(struct mynvme_ctrl *ctrl, bool ready)
{
	struct device *dev = &ctrl->pdev->dev;
	/* CAP.TO counts in units of 500 ms; one more unit as a margin */
	unsigned long timeout_us = (NVME_CAP_TIMEOUT(ctrl->cap) + 1) *
				   500 * USEC_PER_MSEC;
	u32 csts;
	int ret;

	/* stop early if the device is gone, or if enabling it failed */
	ret = read_poll_timeout(mynvme_read_csts, csts,
				csts == ~0U ||
				(ready && (csts & NVME_CSTS_CFS)) ||
				!!(csts & NVME_CSTS_RDY) == ready,
				1000, timeout_us, false, ctrl);
	if (csts == ~0U) {
		dev_err(dev, "CSTS reads as all ones, device gone\n");
		return -ENODEV;
	}
	if (ready && (csts & NVME_CSTS_CFS)) {
		dev_err(dev, "controller fatal status, CSTS %#x\n", csts);
		return -EIO;
	}
	if (ret)
		dev_err(dev, "timeout waiting for RDY=%d, CSTS %#x\n",
			ready, csts);
	return ret;
}

int mynvme_ctrl_disable(struct mynvme_ctrl *ctrl)
{
	u32 cc = readl(ctrl->bar + NVME_REG_CC);

	mynvme_write_cc(ctrl, cc & ~NVME_CC_ENABLE);
	return mynvme_wait_ready(ctrl, false);
}

/*
 * After this the controller does no DMA, so buffers of commands that never
 * completed can be unmapped. An error: it did not stop by itself.
 */
int mynvme_ctrl_stop(struct mynvme_ctrl *ctrl)
{
	int ret = mynvme_ctrl_disable(ctrl);

	if (ret)
		pci_clear_master(ctrl->pdev);	/* cut its DMA from here */
	return ret;
}

/*
 * Gives up on the controller. reset_work then fails the requests in flight;
 * without that, their callers would wait forever.
 */
void mynvme_ctrl_kill(struct mynvme_ctrl *ctrl)
{
	WRITE_ONCE(ctrl->state, MYNVME_DEAD);
	ctrl->admin.dead = true;
	mynvme_ctrl_stop(ctrl);
	queue_work(system_long_wq, &ctrl->reset_work);
}

/* The controller must be disabled, and the admin queue allocated. */
int mynvme_ctrl_enable(struct mynvme_ctrl *ctrl)
{
	struct mynvme_queue *q = &ctrl->admin;
	unsigned int min_shift = NVME_CAP_MPSMIN(ctrl->cap) + 12;
	unsigned int max_shift = NVME_CAP_MPSMAX(ctrl->cap) + 12;
	u32 cc;

	if (PAGE_SHIFT < min_shift || PAGE_SHIFT > max_shift) {
		dev_err(&ctrl->pdev->dev, "page size %lu not supported\n",
			PAGE_SIZE);
		return -ENODEV;
	}

	/* sizes are "number of entries - 1": CQ in bits 27:16, SQ in 11:0 */
	writel((q->depth - 1) << 16 | (q->depth - 1), ctrl->bar + NVME_REG_AQA);
	mynvme_write_asq(ctrl, q->sq_dma);
	lo_hi_writeq(q->cq_dma, ctrl->bar + NVME_REG_ACQ);

	cc = NVME_CC_CSS_NVM | NVME_CC_AMS_RR | NVME_CC_SHN_NONE;
	cc |= (PAGE_SHIFT - 12) << NVME_CC_MPS_SHIFT;
	/* log2 of the entry sizes: 64 bytes and 16 bytes */
	cc |= NVME_CC_IOSQES | NVME_CC_IOCQES;
	mynvme_write_cc(ctrl, cc | NVME_CC_ENABLE);
	return mynvme_wait_ready(ctrl, true);
}
