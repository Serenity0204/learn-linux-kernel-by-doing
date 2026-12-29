// SPDX-License-Identifier: GPL-2.0
/* The block device: requests from blk-mq become NVMe commands. */
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/dma-mapping.h>
#include <linux/module.h>

#include "mynvme.h"
#define CREATE_TRACE_POINTS
#include "mynvme_trace.h"

static unsigned int io_timeout = 30;
module_param(io_timeout, uint, 0444);
MODULE_PARM_DESC(io_timeout, "seconds until an I/O command counts as lost");

/* What we keep with every request; blk-mq allocates it (cmd_size). */
struct mynvme_iod {
	int nents;		/* entries of sg that are mapped, 0: none */
	__le64 *list;		/* PRP list, if one was needed */
	dma_addr_t list_dma;
	u16 status;		/* from the completion */
	/* these two survive a requeue, so queue_rq leaves them alone */
	u8 retries;		/* resets this request has caused */
	bool aborted;		/* the controller said it aborted it */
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

	if (READ_ONCE(ctrl->state) == MYNVME_DEAD)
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
		/* on stable media before it completes, cache or no cache */
		if (rq->cmd_flags & REQ_FUA)
			cmd.rw.control = cpu_to_le16(NVME_RW_FUA);
		status = mynvme_map_data(ctrl, rq, &cmd);
		if (status != BLK_STS_OK)
			return status;
		break;
	default:
		return BLK_STS_NOTSUPP;
	}

	/* starts the timeout; only now may the request be completed */
	blk_mq_start_request(rq);
	trace_mynvme_setup(q->qid, &cmd, blk_rq_bytes(rq));
	mynvme_submit_io(q, &cmd);
	return BLK_STS_OK;
}

/* Runs once for each request whose completion entry has arrived. */
static void mynvme_complete_rq(struct request *rq)
{
	struct mynvme_ctrl *ctrl = rq->q->queuedata;
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);

	trace_mynvme_complete(((struct mynvme_queue *)rq->mq_hctx->driver_data)->qid,
			      rq->tag, iod->status);
	mynvme_unmap_data(ctrl, rq);
	/* the pdu is used again by the next request with this tag */
	iod->retries = 0;
	iod->aborted = false;
	if (iod->status)
		dev_err_ratelimited(&ctrl->pdev->dev,
				    "I/O tag %d failed, status %#x\n",
				    rq->tag, iod->status);
	blk_mq_end_request(rq, iod->status ? BLK_STS_IOERR : BLK_STS_OK);
}

/* Takes all new entries out of the CQ. */
bool mynvme_reap(struct mynvme_queue *q)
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
	struct mynvme_queue *q = data;

	/* fault injection: pretend this interrupt never came */
	if (mynvme_lose_irq(q->ctrl))
		return IRQ_HANDLED;
	return mynvme_reap(q) ? IRQ_HANDLED : IRQ_NONE;
}

/* Asks the controller to give up one command. True: it says it did. */
static bool mynvme_abort(struct mynvme_ctrl *ctrl, u16 qid, u16 cid)
{
	struct nvme_command cmd = {};
	u32 result = 1;
	int ret;

	cmd.abort.opcode = nvme_admin_abort_cmd;
	cmd.abort.sqid = cpu_to_le16(qid);
	cmd.abort.cid = cid;
	atomic_inc(&ctrl->stats.aborts);
	ret = mynvme_admin_sync(ctrl, &cmd, &result);
	dev_warn(&ctrl->pdev->dev, "abort tag %u QID %u: status %d, result %u\n",
		 cid, qid, ret, result);
	/* bit 0 of the result: 0 if the command was aborted */
	return !ret && !(result & 1);
}

/* True if the request is no longer waiting for the device. */
static bool mynvme_done_meanwhile(struct mynvme_queue *q, struct request *rq)
{
	mynvme_reap(q);
	return blk_mq_rq_state(rq) != MQ_RQ_IN_FLIGHT;
}

/*
 * blk-mq calls this when a request has been in flight for too long, from a
 * work item: we may sleep.
 */
static enum blk_eh_timer_return mynvme_timeout(struct request *rq)
{
	struct mynvme_queue *q = rq->mq_hctx->driver_data;
	struct mynvme_ctrl *ctrl = q->ctrl;
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);
	struct device *dev = &ctrl->pdev->dev;

	/* reset_work is coming and takes care of it: ask again later */
	if (READ_ONCE(ctrl->state) != MYNVME_LIVE)
		return BLK_EH_RESET_TIMER;

	atomic_inc(&ctrl->stats.timeouts);

	/* 1. perhaps the command is done and we did not notice */
	if (mynvme_done_meanwhile(q, rq)) {
		atomic_inc(&ctrl->stats.found_in_cq);
		dev_warn(dev, "I/O tag %d QID %u timeout, but its completion was in the CQ\n",
			 rq->tag, q->qid);
		return BLK_EH_DONE;
	}
	dev_warn(dev, "I/O tag %d QID %u timeout\n", rq->tag, q->qid);

	/* 2. the gentle way: ask the controller to abort this one command */
	if (!iod->aborted && mynvme_abort(ctrl, q->qid, rq->tag)) {
		iod->aborted = true;
		return BLK_EH_RESET_TIMER;	/* wait for its completion */
	}
	if (mynvme_done_meanwhile(q, rq))
		return BLK_EH_DONE;

	/* 3. reset; but not again and again for the same request */
	if (iod->retries >= MYNVME_MAX_RETRIES) {
		dev_err(dev, "I/O tag %d timed out after a reset as well, giving up\n",
			rq->tag);
		WRITE_ONCE(ctrl->state, MYNVME_DEAD);
	} else {
		iod->retries++;
		/* does nothing if somebody declared it DEAD meanwhile */
		cmpxchg(&ctrl->state, MYNVME_LIVE, MYNVME_RESETTING);
	}
	queue_work(system_long_wq, &ctrl->reset_work);
	return BLK_EH_DONE;	/* reset_work ends or requeues it */
}

/* For one started request, with the controller stopped. */
static bool mynvme_reclaim_one(struct request *rq, void *data)
{
	struct mynvme_ctrl *ctrl = data;
	struct mynvme_iod *iod = blk_mq_rq_to_pdu(rq);

	/* its completion did arrive: .complete ends it, hands off */
	if (blk_mq_request_completed(rq))
		return true;

	if (READ_ONCE(ctrl->state) == MYNVME_DEAD) {
		iod->status = NVME_SC_HOST_PATH_ERROR;
		atomic_inc(&ctrl->stats.failed);
		blk_mq_complete_request(rq);
	} else {
		/* queue_rq will map it again */
		mynvme_unmap_data(ctrl, rq);
		blk_mq_requeue_request(rq, false);
		atomic_inc(&ctrl->stats.requeued);
	}
	return true;
}

/*
 * Ends or requeues every request in flight, each exactly once. Only for
 * reset_work: nothing else may be completing requests at the same time.
 */
void mynvme_reclaim_requests(struct mynvme_ctrl *ctrl)
{
	blk_mq_tagset_busy_iter(&ctrl->tagset, mynvme_reclaim_one, ctrl);
	blk_mq_tagset_wait_completed_request(&ctrl->tagset);
}

static int mynvme_init_hctx(struct blk_mq_hw_ctx *hctx, void *data,
			    unsigned int hctx_idx)
{
	struct mynvme_ctrl *ctrl = data;

	hctx->driver_data = &ctrl->io[hctx_idx];
	return 0;
}

/*
 * Which hardware queue a CPU uses. Ordinary requests go to the queue whose
 * interrupt comes back to that CPU; the I/O vectors start at 1. Polled
 * requests (REQ_POLLED) go to the queues after those.
 */
static void mynvme_map_queues(struct blk_mq_tag_set *set)
{
	struct mynvme_ctrl *ctrl = set->driver_data;
	struct blk_mq_queue_map *map = &set->map[HCTX_TYPE_DEFAULT];

	map->nr_queues = ctrl->nr_irq;
	map->queue_offset = 0;
	blk_mq_map_hw_queues(map, &ctrl->pdev->dev, 1);
	if (set->nr_maps == 1)
		return;

	/* no queues of their own for reads */
	set->map[HCTX_TYPE_READ].nr_queues = 0;
	map = &set->map[HCTX_TYPE_POLL];
	map->nr_queues = ctrl->nr_io - ctrl->nr_irq;
	map->queue_offset = ctrl->nr_irq;
	blk_mq_map_queues(map);
}

/* A task that waits for a polled request calls this again and again. */
static int mynvme_poll(struct blk_mq_hw_ctx *hctx, struct io_comp_batch *iob)
{
	return mynvme_reap(hctx->driver_data);
}

static const struct blk_mq_ops mynvme_mq_ops = {
	.queue_rq	= mynvme_queue_rq,
	.complete	= mynvme_complete_rq,
	.init_hctx	= mynvme_init_hctx,
	.map_queues	= mynvme_map_queues,
	.timeout	= mynvme_timeout,
	.poll		= mynvme_poll,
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
		.features		= ctrl->vwc ? BLK_FEAT_WRITE_CACHE |
							      BLK_FEAT_FUA : 0,
	};
	struct gendisk *disk;
	int ret;

	set->ops = &mynvme_mq_ops;
	set->nr_hw_queues = ctrl->nr_io;
	/* default, read and poll: a map for each, if there are polled queues */
	set->nr_maps = ctrl->nr_io > ctrl->nr_irq ? HCTX_MAX_TYPES : 1;
	/* one SQ entry stays empty, so that full and empty differ */
	set->queue_depth = MYNVME_IOQ_DEPTH - 1;
	set->numa_node = dev_to_node(&ctrl->pdev->dev);
	set->cmd_size = sizeof(struct mynvme_iod);
	set->driver_data = ctrl;
	set->timeout = io_timeout * HZ;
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
	disable_work_sync(&ctrl->reset_work);
	ctrl->disk = NULL;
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
	/*
	 * A command lost while del_gendisk() was waiting still needed a reset.
	 * Now there is no request left: no more resets, and wait for one that
	 * runs, because it uses the disk.
	 */
	disable_work_sync(&ctrl->reset_work);
	put_disk(ctrl->disk);
}
