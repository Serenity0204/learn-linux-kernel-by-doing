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

static void mynvme_unmap_data(struct mynvme_ctrl *ctrl, struct request *rq)
{
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);

	if (iod->list)
		dma_pool_free(ctrl->prp_pool, iod->list, iod->list_dma);
	if (iod->nents)
		dma_unmap_sg(&ctrl->pdev->dev, iod->sg, iod->nents,
			     rq_dma_dir(rq));
}

/* Maps the memory of the request for the device and fills the PRPs. */
static blk_status_t mynvme_map_data(struct mynvme_ctrl *ctrl,
				    struct request *rq,
				    struct nvme_command *cmd)
{
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);
	struct device *dev = &ctrl->pdev->dev;
	int nents, ret;

	sg_init_table(iod->sg, blk_rq_nr_phys_segments(rq));
	nents = blk_rq_map_sg(rq, iod->sg);
	if (!dma_map_sg(dev, iod->sg, nents, rq_dma_dir(rq)))
		return BLK_STS_RESOURCE;	/* try again later */
	iod->nents = nents;

	ret = mynvme_setup_prp(ctrl, cmd, iod->sg, blk_rq_bytes(rq),
			       &iod->list, &iod->list_dma);
	if (ret) {
		mynvme_unmap_data(ctrl, rq);
		return ret == -ENOMEM ? BLK_STS_RESOURCE : BLK_STS_IOERR;
	}
	return BLK_STS_OK;
}

static blk_status_t mynvme_queue_rq(struct blk_mq_hw_ctx *hctx,
				    const struct blk_mq_queue_data *bd)
{
	struct mynvme_queue *q = hctx->driver_data;
	struct mynvme_ctrl *ctrl = q->ctrl;
	struct request *rq = bd->rq;
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);
	struct nvme_command cmd = {};
	blk_status_t status;

	if (READ_ONCE(ctrl->dead))
		return BLK_STS_IOERR;

	iod->nents = 0;
	iod->list = NULL;
	/*
	 * The tag is ours until the request ends, and no two requests in this
	 * queue share one: it serves as the command identifier.
	 */
	cmd.common.command_id = rq->tag;
	cmd.common.nsid = cpu_to_le32(MYNVME_NSID);

	switch (req_op(rq)) {
	case REQ_OP_FLUSH:
		cmd.common.opcode = nvme_cmd_flush;
		break;
	case REQ_OP_READ:
	case REQ_OP_WRITE:
		cmd.rw.opcode = rq_data_dir(rq) == WRITE ? nvme_cmd_write :
							   nvme_cmd_read;
		/* the block layer counts in 512 byte sectors */
		cmd.rw.slba = cpu_to_le64(blk_rq_pos(rq) >>
					  (ctrl->lba_shift - SECTOR_SHIFT));
		cmd.rw.length = cpu_to_le16((blk_rq_bytes(rq) >>
					     ctrl->lba_shift) - 1);
		status = mynvme_map_data(ctrl, rq, &cmd);
		if (status != BLK_STS_OK)
			return status;
		break;
	default:
		return BLK_STS_NOTSUPP;
	}

	/* starts the timeout; only now may the request be completed */
	blk_mq_start_request(rq);
	mynvme_submit(q, &cmd);
	return BLK_STS_OK;
}

/* Runs once for each request whose completion entry has arrived. */
static void mynvme_complete_rq(struct request *rq)
{
	struct mynvme_ctrl *ctrl = rq->q->queuedata;
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);

	mynvme_unmap_data(ctrl, rq);
	if (iod->status)
		dev_err_ratelimited(&ctrl->pdev->dev,
				    "I/O tag %d failed, status %#x\n",
				    rq->tag, iod->status);
	blk_mq_end_request(rq, iod->status ? BLK_STS_IOERR : BLK_STS_OK);
}

/* Takes all new entries out of the CQ. */
static bool mynvme_handle_cq(struct mynvme_queue *q)
{
	struct mynvme_ctrl *ctrl = q->ctrl;
	struct nvme_completion cqe;
	unsigned long flags;
	bool found = false;

	spin_lock_irqsave(&q->cq_lock, flags);
	while (mynvme_poll_cqe(q, &cqe)) {
		struct request *rq;

		found = true;
		rq = blk_mq_tag_to_rq(ctrl->tagset.tags[q->qid - 1],
				      cqe.command_id);
		/* never trust an index that the device hands us */
		if (!rq || blk_mq_rq_state(rq) != MQ_RQ_IN_FLIGHT) {
			dev_err_ratelimited(&ctrl->pdev->dev,
					    "completion for unknown tag %u\n",
					    cqe.command_id);
			continue;
		}
		((struct mynvme_iod *)blk_mq_rq_to_pdu(rq))->status =
			le16_to_cpu(cqe.status) >> 1;
		/* fault injection: pretend this completion never came */
		if (!blk_should_fake_timeout(rq->q))
			blk_mq_complete_request(rq);
	}
	spin_unlock_irqrestore(&q->cq_lock, flags);
	return found;
}

irqreturn_t mynvme_irq(int irq, void *data)
{
	return mynvme_handle_cq(data) ? IRQ_HANDLED : IRQ_NONE;
}

static int mynvme_init_hctx(struct blk_mq_hw_ctx *hctx, void *data,
			    unsigned int hctx_idx)
{
	struct mynvme_ctrl *ctrl = data;

	hctx->driver_data = &ctrl->io[hctx_idx];
	return 0;
}

/*
 * Which hardware queue a CPU uses: the one whose interrupt comes back to it.
 * The I/O vectors start at 1.
 */
static void mynvme_map_queues(struct blk_mq_tag_set *set)
{
	struct mynvme_ctrl *ctrl = set->driver_data;

	blk_mq_map_hw_queues(&set->map[HCTX_TYPE_DEFAULT], &ctrl->pdev->dev,
			     1);
}

static const struct blk_mq_ops mynvme_mq_ops = {
	.queue_rq	= mynvme_queue_rq,
	.complete	= mynvme_complete_rq,
	.init_hctx	= mynvme_init_hctx,
	.map_queues	= mynvme_map_queues,
};

static const struct block_device_operations mynvme_fops = {
	.owner		= THIS_MODULE,
};

int mynvme_disk_add(struct mynvme_ctrl *ctrl)
{
	struct blk_mq_tag_set *set = &ctrl->tagset;
	/* tell the block layer what it must not send us */
	struct queue_limits lim = {
		.logical_block_size	= 1 << ctrl->lba_shift,
		.physical_block_size	= 1 << ctrl->lba_shift,
		/* a bounce buffer (swiotlb) limits how much can be mapped */
		.max_hw_sectors		= min_t(size_t, ctrl->max_bytes,
						dma_max_mapping_size(&ctrl->pdev->dev)) >>
					  SECTOR_SHIFT,
		.max_segments		= MYNVME_MAX_SEGS,
		/* PRP: no gaps inside a page */
		.virt_boundary_mask	= PAGE_SIZE - 1,
		/* PRP1: a data buffer starts at a multiple of 4 */
		.dma_alignment		= 3,
		.features		= ctrl->vwc ? BLK_FEAT_WRITE_CACHE : 0,
	};
	struct gendisk *disk;
	int ret;

	set->ops = &mynvme_mq_ops;
	set->nr_hw_queues = ctrl->nr_io;
	/* one SQ entry stays empty, so that full and empty differ */
	set->queue_depth = MYNVME_IOQ_DEPTH - 1;
	set->numa_node = dev_to_node(&ctrl->pdev->dev);
	set->cmd_size = sizeof(struct mynvme_iod);
	set->driver_data = ctrl;
	ret = blk_mq_alloc_tag_set(set);
	if (ret)
		return ret;

	disk = blk_mq_alloc_disk(set, &lim, ctrl);
	if (IS_ERR(disk)) {
		ret = PTR_ERR(disk);
		goto err_tagset;
	}
	disk->fops = &mynvme_fops;
	disk->private_data = ctrl;
	snprintf(disk->disk_name, sizeof(disk->disk_name), "mynvme%dn%u",
		 ctrl->instance, MYNVME_NSID);
	set_capacity(disk,
		     ctrl->nsze << (ctrl->lba_shift - SECTOR_SHIFT));
	ctrl->disk = disk;

	/* the disk is live, and I/O arrives, before this returns */
	ret = device_add_disk(&ctrl->pdev->dev, disk, NULL);
	if (ret)
		goto err_disk;
	return 0;

err_disk:
	put_disk(disk);
err_tagset:
	blk_mq_free_tag_set(set);
	return ret;
}

void mynvme_disk_remove(struct mynvme_ctrl *ctrl)
{
	/*
	 * Writes back dirty data, stops new I/O, freezes the queue until the
	 * requests in flight are done, and removes the disk. Files that are
	 * still open get errors from then on.
	 */
	del_gendisk(ctrl->disk);
	put_disk(ctrl->disk);
}
