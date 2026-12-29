// SPDX-License-Identifier: GPL-2.0
/*
 * lkdrd: RAM disks on blk-mq, /dev/lkdrd0 and /dev/lkdrd1.
 * Writing 1 to /sys/block/lkdrdN/fail makes every request of that disk fail.
 */
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/highmem.h>
#include <linux/module.h>
#include <linux/vmalloc.h>

#define NR_DISKS	2

static unsigned int size_mb = 16;
module_param(size_mb, uint, 0444);
MODULE_PARM_DESC(size_mb, "size of each disk in MiB");

struct lkdrd {
	struct blk_mq_tag_set set;
	struct gendisk *disk;
	u8 *data;
	bool fail;
};

static struct lkdrd disks[NR_DISKS];

static blk_status_t lkdrd_queue_rq(struct blk_mq_hw_ctx *hctx,
				   const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct lkdrd *d = rq->q->queuedata;
	u8 *pos = d->data + (blk_rq_pos(rq) << SECTOR_SHIFT);
	struct req_iterator iter;
	struct bio_vec bvec;

	blk_mq_start_request(rq);

	if (READ_ONCE(d->fail))
		return BLK_STS_IOERR;

	switch (req_op(rq)) {
	case REQ_OP_READ:
		rq_for_each_segment(bvec, rq, iter) {
			memcpy_to_bvec(&bvec, pos);
			pos += bvec.bv_len;
		}
		break;
	case REQ_OP_WRITE:
		rq_for_each_segment(bvec, rq, iter) {
			memcpy_from_bvec(pos, &bvec);
			pos += bvec.bv_len;
		}
		break;
	default:
		return BLK_STS_NOTSUPP;
	}

	blk_mq_end_request(rq, BLK_STS_OK);
	return BLK_STS_OK;
}

static const struct blk_mq_ops lkdrd_mq_ops = {
	.queue_rq = lkdrd_queue_rq,
};

static const struct block_device_operations lkdrd_fops = {
	.owner = THIS_MODULE,
};

static ssize_t fail_show(struct device *dev, struct device_attribute *attr,
			 char *buf)
{
	struct lkdrd *d = dev_to_disk(dev)->private_data;

	return sysfs_emit(buf, "%d\n", READ_ONCE(d->fail));
}

static ssize_t fail_store(struct device *dev, struct device_attribute *attr,
			  const char *buf, size_t len)
{
	struct lkdrd *d = dev_to_disk(dev)->private_data;
	bool val;
	int ret;

	ret = kstrtobool(buf, &val);
	if (ret)
		return ret;
	WRITE_ONCE(d->fail, val);
	return len;
}
static DEVICE_ATTR_RW(fail);

static struct attribute *lkdrd_attrs[] = {
	&dev_attr_fail.attr,
	NULL,
};
ATTRIBUTE_GROUPS(lkdrd);

static int lkdrd_create(struct lkdrd *d, int index)
{
	struct queue_limits lim = {
		.logical_block_size = SECTOR_SIZE,
		.physical_block_size = PAGE_SIZE,
	};
	int ret;

	d->data = vzalloc((size_t)size_mb << 20);
	if (!d->data)
		return -ENOMEM;

	ret = blk_mq_alloc_sq_tag_set(&d->set, &lkdrd_mq_ops, 64, 0);
	if (ret)
		goto err_data;

	d->disk = blk_mq_alloc_disk(&d->set, &lim, d);
	if (IS_ERR(d->disk)) {
		ret = PTR_ERR(d->disk);
		goto err_set;
	}
	d->disk->fops = &lkdrd_fops;
	d->disk->private_data = d;
	snprintf(d->disk->disk_name, DISK_NAME_LEN, "lkdrd%d", index);
	set_capacity(d->disk, (sector_t)size_mb << (20 - SECTOR_SHIFT));

	/* from here on, requests can arrive */
	ret = device_add_disk(NULL, d->disk, lkdrd_groups);
	if (ret)
		goto err_disk;
	return 0;

err_disk:
	put_disk(d->disk);
err_set:
	blk_mq_free_tag_set(&d->set);
err_data:
	vfree(d->data);
	return ret;
}

static void lkdrd_destroy(struct lkdrd *d)
{
	del_gendisk(d->disk);
	put_disk(d->disk);
	blk_mq_free_tag_set(&d->set);
	vfree(d->data);
}

static int __init lkdrd_init(void)
{
	int i, ret;

	for (i = 0; i < NR_DISKS; i++) {
		ret = lkdrd_create(&disks[i], i);
		if (ret)
			goto err;
	}
	return 0;
err:
	while (i--)
		lkdrd_destroy(&disks[i]);
	return ret;
}

static void __exit lkdrd_exit(void)
{
	int i;

	for (i = 0; i < NR_DISKS; i++)
		lkdrd_destroy(&disks[i]);
}

module_init(lkdrd_init);
module_exit(lkdrd_exit);
MODULE_DESCRIPTION("RAM disks on blk-mq");
MODULE_LICENSE("GPL");
