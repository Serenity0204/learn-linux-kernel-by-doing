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

static void lkdm_leg_failed(struct lkdm_leg *leg)
{
	if (!READ_ONCE(leg->dead)) {
		WRITE_ONCE(leg->dead, true);
		pr_warn("leg %pg failed, not using it any more\n", leg->bdev);
	}
}

static struct lkdm_leg *lkdm_leg_of(struct bio *clone)
{
	return clone->bi_bdev == mirror.leg[0].bdev ? &mirror.leg[0] :
						      &mirror.leg[1];
}

static void lkdm_finish(struct lkdm_io *io, blk_status_t status)
{
	struct bio *orig = io->orig;

	mempool_free(io, &mirror.io_pool);
	bio_endio_status(orig, status);
}

/* Send a copy of io->orig to one leg. The data pages are shared, not copied. */
static void lkdm_submit_clone(struct lkdm_io *io, int i, bio_end_io_t *end_io)
{
	struct bio *clone;

	clone = bio_alloc_clone(mirror.leg[i].bdev, io->orig, GFP_NOIO,
				&mirror.bio_set);
	clone->bi_end_io = end_io;
	clone->bi_private = io;
	submit_bio_noacct(clone);
}

/* may run in interrupt context */
static void lkdm_write_done(struct bio *clone)
{
	struct lkdm_io *io = clone->bi_private;

	if (clone->bi_status)
		lkdm_leg_failed(lkdm_leg_of(clone));
	else
		atomic_inc(&io->ok);
	bio_put(clone);

	if (atomic_dec_and_test(&io->pending))
		lkdm_finish(io, atomic_read(&io->ok) ? BLK_STS_OK :
						       BLK_STS_IOERR);
}

static void lkdm_write(struct lkdm_io *io)
{
	bool use[NR_LEGS];
	int i, n = 0;

	for (i = 0; i < NR_LEGS; i++) {
		use[i] = !READ_ONCE(mirror.leg[i].dead);
		n += use[i];
	}
	if (!n) {
		lkdm_finish(io, BLK_STS_IOERR);
		return;
	}

	/* set before the first submit: a clone may finish at once */
	atomic_set(&io->pending, n);
	for (i = 0; i < NR_LEGS; i++)
		if (use[i])
			lkdm_submit_clone(io, i, lkdm_write_done);
}

static int lkdm_read_leg(void)
{
	int i;

	for (i = 0; i < NR_LEGS; i++)
		if (!READ_ONCE(mirror.leg[i].dead))
			return i;
	return -1;
}

static void lkdm_read(struct lkdm_io *io);

/* may run in interrupt context: the retry is left to a work item */
static void lkdm_read_done(struct bio *clone)
{
	struct lkdm_io *io = clone->bi_private;
	blk_status_t status = clone->bi_status;

	bio_put(clone);
	if (!status) {
		lkdm_finish(io, BLK_STS_OK);
		return;
	}
	lkdm_leg_failed(&mirror.leg[io->leg]);
	queue_work(mirror.wq, &io->retry);
}

static void lkdm_read(struct lkdm_io *io)
{
	io->leg = lkdm_read_leg();
	if (io->leg < 0) {
		lkdm_finish(io, BLK_STS_IOERR);
		return;
	}
	lkdm_submit_clone(io, io->leg, lkdm_read_done);
}

static void lkdm_retry(struct work_struct *work)
{
	lkdm_read(container_of(work, struct lkdm_io, retry));
}

static void lkdm_submit_bio(struct bio *bio)
{
	struct lkdm_io *io;

	/* a mempool: under memory pressure we still make progress */
	io = mempool_alloc(&mirror.io_pool, GFP_NOIO);
	io->orig = bio;
	atomic_set(&io->ok, 0);
	INIT_WORK(&io->retry, lkdm_retry);

	if (bio_data_dir(bio) == WRITE)
		lkdm_write(io);
	else
		lkdm_read(io);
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
