// SPDX-License-Identifier: GPL-2.0
/* Admin commands, one at a time, completion found by polling. */
#include <linux/iopoll.h>

#include "mynvme.h"

#define MYNVME_ADMIN_TIMEOUT_US	(5 * USEC_PER_SEC)

/* TODO(5): after a timeout, stop the controller with mynvme_ctrl_kill() */
int mynvme_admin_sync(struct mynvme_ctrl *ctrl, struct nvme_command *cmd,
		      u32 *result)
{
	struct device *dev = &ctrl->pdev->dev;
	struct mynvme_queue *q = &ctrl->admin;
	struct nvme_completion cqe;
	bool found;
	u16 cid;
	int ret;

	mutex_lock(&ctrl->admin_lock);
	if (q->dead) {
		ret = -EIO;
		goto out;
	}

	cid = q->next_cid++;
	cmd->common.command_id = cid;
	mynvme_submit(q, cmd);

	ret = read_poll_timeout(mynvme_poll_cqe, found, found,
				50, MYNVME_ADMIN_TIMEOUT_US, false, q, &cqe);
	if (ret) {
		dev_err(dev, "admin command %#x (cid %u) timed out\n",
			cmd->common.opcode, cid);
		goto kill;
	}
	if (cqe.command_id != cid) {
		dev_err(dev, "completion for cid %u, expected %u\n",
			cqe.command_id, cid);
		ret = -EIO;
		goto kill;
	}

	if (result)
		*result = le32_to_cpu(cqe.result.u32);
	ret = le16_to_cpu(cqe.status) >> 1;	/* drop the phase bit */
	goto out;

kill:
	/*
	 * The device may still be working on the command. Stop it, so that
	 * it cannot write to memory we are about to reuse.
	 */
	q->dead = true;
	if (mynvme_ctrl_disable(ctrl))
		pci_clear_master(ctrl->pdev);	/* it did not stop: cut DMA */
out:
	mutex_unlock(&ctrl->admin_lock);
	return ret;
}
