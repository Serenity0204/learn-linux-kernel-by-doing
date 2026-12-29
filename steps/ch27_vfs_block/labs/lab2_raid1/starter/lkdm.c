// SPDX-License-Identifier: GPL-2.0
/*
 * lkdm: a mirror (RAID1) of two block devices, /dev/lkdm0.
 *
 * A write goes to both legs and succeeds if at least one of them took it.
 * A read goes to one leg; if it fails, it is tried again on the other.
 * A leg that failed once is not used any more.
 */
#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/workqueue.h>

#define NR_LEGS	2

static char *legs[NR_LEGS] = { "/dev/lkdrd0", "/dev/lkdrd1" };
module_param_array(legs, charp, NULL, 0444);
MODULE_PARM_DESC(legs, "the two block devices to mirror");

struct lkdm_leg {
	struct file *file;		/* holds the device open and claimed */
	struct block_device *bdev;
	bool dead;
};

static struct {
	struct gendisk *disk;
	struct lkdm_leg leg[NR_LEGS];
	struct bio_set bio_set;		/* for the clones */
	mempool_t io_pool;		/* for struct lkdm_io */
	struct workqueue_struct *wq;	/* for read retries */
} mirror;

/* one per bio that the mirror receives */
struct lkdm_io {
	struct bio *orig;
	atomic_t pending;		/* clones not finished yet */
	atomic_t ok;			/* writes that succeeded */
	int leg;			/* reads: which leg is being tried */
	struct work_struct retry;
};

static void __maybe_unused lkdm_finish(struct lkdm_io *io, blk_status_t status)
{
	struct bio *orig = io->orig;

	mempool_free(io, &mirror.io_pool);
	bio_endio_status(orig, status);
}

/*
 * TODO(3): send a write to both legs, and end the original bio when the last
 * clone has finished.
 *
 * TODO(4): send a read to one leg, and retry on the other if it fails.
 * Do not use a leg again after it failed.
 */

static void lkdm_submit_bio(struct bio *bio)
{
	/* TODO(3) and TODO(4) replace this line. */
	bio_io_error(bio);
}

static const struct block_device_operations lkdm_fops = {
	.owner = THIS_MODULE,
	.submit_bio = lkdm_submit_bio,
};

static void lkdm_close_legs(void)
{
	int i;

	for (i = 0; i < NR_LEGS; i++)
		if (mirror.leg[i].file)
			bdev_fput(mirror.leg[i].file);
}

static int lkdm_open_legs(void)
{
	int i;

	for (i = 0; i < NR_LEGS; i++) {
		struct file *file;

		/* a non-NULL holder claims the device: nobody can mount it */
		file = bdev_file_open_by_path(legs[i],
					      BLK_OPEN_READ | BLK_OPEN_WRITE,
					      &mirror, NULL);
		if (IS_ERR(file)) {
			pr_err("cannot open %s: %pe\n", legs[i], file);
			lkdm_close_legs();
			return PTR_ERR(file);
		}
		mirror.leg[i].file = file;
		mirror.leg[i].bdev = file_bdev(file);
	}
	return 0;
}

static int __init lkdm_init(void)
{
	struct queue_limits lim = {
		.logical_block_size = SECTOR_SIZE,
	};
	sector_t size;
	int ret;

	ret = lkdm_open_legs();
	if (ret)
		return ret;
	size = min(bdev_nr_sectors(mirror.leg[0].bdev),
		   bdev_nr_sectors(mirror.leg[1].bdev));

	/*
	 * NEED_RESCUER: we allocate two clones inside ->submit_bio(), and the
	 * first one is not issued before we return. Without the rescuer the
	 * second allocation can wait for it forever when memory is low.
	 */
	ret = bioset_init(&mirror.bio_set, BIO_POOL_SIZE, 0,
			  BIOSET_NEED_RESCUER);
	if (ret)
		goto err_legs;
	ret = mempool_init_kmalloc_pool(&mirror.io_pool, BIO_POOL_SIZE,
					sizeof(struct lkdm_io));
	if (ret)
		goto err_bioset;
	mirror.wq = alloc_workqueue("lkdm", WQ_MEM_RECLAIM, 0);
	if (!mirror.wq) {
		ret = -ENOMEM;
		goto err_pool;
	}

	mirror.disk = blk_alloc_disk(&lim, NUMA_NO_NODE);
	if (IS_ERR(mirror.disk)) {
		ret = PTR_ERR(mirror.disk);
		goto err_wq;
	}
	mirror.disk->fops = &lkdm_fops;
	strscpy(mirror.disk->disk_name, "lkdm0", DISK_NAME_LEN);
	set_capacity(mirror.disk, size);

	ret = add_disk(mirror.disk);
	if (ret)
		goto err_disk;
	return 0;

err_disk:
	put_disk(mirror.disk);
err_wq:
	destroy_workqueue(mirror.wq);
err_pool:
	mempool_exit(&mirror.io_pool);
err_bioset:
	bioset_exit(&mirror.bio_set);
err_legs:
	lkdm_close_legs();
	return ret;
}

static void __exit lkdm_exit(void)
{
	del_gendisk(mirror.disk);
	destroy_workqueue(mirror.wq);	/* finishes the queued retries */
	put_disk(mirror.disk);
	mempool_exit(&mirror.io_pool);
	bioset_exit(&mirror.bio_set);
	lkdm_close_legs();
}

module_init(lkdm_init);
module_exit(lkdm_exit);
MODULE_DESCRIPTION("a small RAID1");
MODULE_LICENSE("GPL");
