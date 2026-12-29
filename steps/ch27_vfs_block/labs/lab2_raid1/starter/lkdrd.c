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

	blk_mq_start_request(rq);

	if (READ_ONCE(d->fail))
		return BLK_STS_IOERR;

	/*
	 * TODO(2): copy the data of the request between its pages and
	 * d->data, for REQ_OP_READ and REQ_OP_WRITE, then complete it.
	 */
	return BLK_STS_IOERR;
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
	/*
	 * TODO(1): allocate the memory (size_mb MiB), a tag set with one
	 * hardware queue and a disk named lkdrd<index>; set its capacity and
	 * add it with device_add_disk(NULL, disk, lkdrd_groups).
	 * On failure undo what was done, in reverse order.
	 */
	(void)lkdrd_groups;	/* delete this line when you use it */
	return 0;
}

static void lkdrd_destroy(struct lkdrd *d)
{
	/* TODO(1): the reverse of lkdrd_create(). */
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
