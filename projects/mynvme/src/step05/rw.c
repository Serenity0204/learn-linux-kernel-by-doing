// SPDX-License-Identifier: GPL-2.0
/* One read or write at a time, completion found by polling. */
#include <linux/dma-mapping.h>
#include <linux/iopoll.h>

#include "mynvme.h"

#define MYNVME_IO_TIMEOUT_US	(5 * USEC_PER_SEC)

/* Sends one command on an I/O queue and waits for its completion. */
static int mynvme_io_sync(struct mynvme_ctrl *ctrl, struct nvme_command *cmd)
{
	struct mynvme_queue *q = &ctrl->io[0];
	struct nvme_completion cqe;
	bool found;
	u16 cid;
	int ret;

	if (READ_ONCE(ctrl->dead))
		return -EIO;
	cid = q->next_cid++;
	cmd->common.command_id = cid;
	mynvme_submit(q, cmd);

	ret = read_poll_timeout(mynvme_poll_cqe, found, found,
				10, MYNVME_IO_TIMEOUT_US, false, q, &cqe);
	if (ret || cqe.command_id != cid) {
		dev_err(&ctrl->pdev->dev, "I/O command %#x (cid %u) %s\n",
			cmd->common.opcode, cid,
			ret ? "timed out" : "got a wrong completion");
		/* the device must not touch the buffer after we return */
		mynvme_ctrl_kill(ctrl);
		return ret ? ret : -EIO;
	}
	return le16_to_cpu(cqe.status) >> 1;
}

int mynvme_rw_sync(struct mynvme_ctrl *ctrl, bool write, u64 lba, u32 blocks,
		   struct scatterlist *sgl, int nents)
{
	struct device *dev = &ctrl->pdev->dev;
	enum dma_data_direction dir = write ? DMA_TO_DEVICE : DMA_FROM_DEVICE;
	struct nvme_command cmd = {};
	dma_addr_t list_dma;
	__le64 *list;
	int ret;

	/* streaming DMA: the buffer belongs to the device until unmapped */
	if (!dma_map_sg(dev, sgl, nents, dir))
		return -ENOMEM;

	cmd.rw.opcode = write ? nvme_cmd_write : nvme_cmd_read;
	cmd.rw.nsid = cpu_to_le32(MYNVME_NSID);
	cmd.rw.slba = cpu_to_le64(lba);
	cmd.rw.length = cpu_to_le16(blocks - 1);
	ret = mynvme_setup_prp(ctrl, &cmd, sgl, blocks << ctrl->lba_shift,
			       &list, &list_dma);
	if (ret)
		goto unmap;

	ret = mynvme_io_sync(ctrl, &cmd);

	if (list)
		dma_pool_free(ctrl->prp_pool, list, list_dma);
unmap:
	/* the nents given to dma_map_sg(), not the number it returned */
	dma_unmap_sg(dev, sgl, nents, dir);
	return ret;
}
