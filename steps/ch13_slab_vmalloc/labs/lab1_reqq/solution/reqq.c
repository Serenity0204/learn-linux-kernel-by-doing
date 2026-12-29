// SPDX-License-Identifier: GPL-2.0
/*
 * /dev/reqq: a queue of small messages. Every queued message is one
 * struct lkd_req from our own slab cache, backed by a mempool.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/mempool.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/fs.h>

#define REQ_DATA	128
#define POOL_MIN	4

struct lkd_req {
	struct list_head node;	/* on reqq while queued */
	u32 len;		/* bytes used in data[] */
	char data[REQ_DATA];	/* the only part user space may touch */
};

/* set to 1 and the pool cannot get new objects from the cache */
static bool fail_alloc;
module_param(fail_alloc, bool, 0644);

static LIST_HEAD(reqq);
static DEFINE_SPINLOCK(reqq_lock);
static atomic_t allocs, ctor_calls, dirty, queued;

static struct kmem_cache *req_cache;
static mempool_t *req_pool;

/* An object handed out must look exactly as the constructor left it. */
static void check_fresh(struct lkd_req *req)
{
	atomic_inc(&allocs);
	if (!list_empty(&req->node) || req->len)
		atomic_inc(&dirty);
}

/* Runs once per object, when the cache gets a new slab. */
static void req_ctor(void *obj)
{
	struct lkd_req *req = obj;

	atomic_inc(&ctor_calls);
	INIT_LIST_HEAD(&req->node);
	req->len = 0;
}

static void *req_pool_alloc(gfp_t gfp, void *cache)
{
	if (READ_ONCE(fail_alloc))
		return NULL;
	return kmem_cache_alloc(cache, gfp);
}

static struct lkd_req *req_alloc(bool nonblock)
{
	return mempool_alloc(req_pool, nonblock ? GFP_NOWAIT : GFP_KERNEL);
}

static void req_free(struct lkd_req *req)
{
	/* back to the constructed state: the constructor will not run again */
	INIT_LIST_HEAD(&req->node);
	req->len = 0;
	mempool_free(req, req_pool);
}

static struct lkd_req *req_pop(void)
{
	struct lkd_req *req;

	spin_lock(&reqq_lock);
	req = list_first_entry_or_null(&reqq, struct lkd_req, node);
	if (req) {
		list_del(&req->node);
		atomic_dec(&queued);
	}
	spin_unlock(&reqq_lock);
	return req;
}

static ssize_t reqq_write(struct file *file, const char __user *ubuf,
			  size_t len, loff_t *ppos)
{
	struct lkd_req *req;

	if (!len || len > REQ_DATA)
		return -EINVAL;
	/* no lock is held here: a blocking allocation may wait for read() */
	req = req_alloc(file->f_flags & O_NONBLOCK);
	if (!req)
		return -EAGAIN;
	check_fresh(req);
	if (copy_from_user(req->data, ubuf, len)) {
		req_free(req);
		return -EFAULT;
	}
	req->len = len;
	spin_lock(&reqq_lock);
	list_add_tail(&req->node, &reqq);
	atomic_inc(&queued);
	spin_unlock(&reqq_lock);
	return len;
}

static ssize_t reqq_read(struct file *file, char __user *ubuf,
			 size_t len, loff_t *ppos)
{
	struct lkd_req *req = req_pop();
	ssize_t ret;

	if (!req)
		return 0;	/* empty */
	ret = min_t(size_t, len, req->len);
	if (copy_to_user(ubuf, req->data, ret))
		ret = -EFAULT;
	req_free(req);
	return ret;
}

static ssize_t stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	return sysfs_emit(buf,
			  "object_size %zu\nallocs %d\nctor_calls %d\ndirty %d\nqueued %d\npool %d %d\n",
			  sizeof(struct lkd_req), atomic_read(&allocs),
			  atomic_read(&ctor_calls), atomic_read(&dirty),
			  atomic_read(&queued),
			  req_pool ? req_pool->curr_nr : 0,
			  req_pool ? req_pool->min_nr : 0);
}
static DEVICE_ATTR_RO(stats);

static struct attribute *reqq_attrs[] = {
	&dev_attr_stats.attr,
	NULL
};
ATTRIBUTE_GROUPS(reqq);

static const struct file_operations reqq_fops = {
	.owner = THIS_MODULE,
	.read = reqq_read,
	.write = reqq_write,
};

static struct miscdevice reqq_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "reqq",
	.fops = &reqq_fops,
	.groups = reqq_groups,
};

static int __init reqq_init(void)
{
	struct kmem_cache_args args = {
		.ctor = req_ctor,
		.useroffset = offsetof(struct lkd_req, data),
		.usersize = sizeof_field(struct lkd_req, data),
	};
	int ret = -ENOMEM;

	req_cache = kmem_cache_create("lkd_req", sizeof(struct lkd_req), &args,
				      SLAB_HWCACHE_ALIGN);
	if (!req_cache)
		return -ENOMEM;
	req_pool = mempool_create(POOL_MIN, req_pool_alloc, mempool_free_slab,
				  req_cache);
	if (!req_pool)
		goto err_cache;
	ret = misc_register(&reqq_dev);
	if (ret)
		goto err_pool;
	return 0;

err_pool:
	mempool_destroy(req_pool);
err_cache:
	kmem_cache_destroy(req_cache);
	return ret;
}

static void __exit reqq_exit(void)
{
	struct lkd_req *req;

	misc_deregister(&reqq_dev);
	/* everything goes back before the pool and the cache go away */
	while ((req = req_pop()))
		req_free(req);
	mempool_destroy(req_pool);
	kmem_cache_destroy(req_cache);
}

module_init(reqq_init);
module_exit(reqq_exit);
MODULE_DESCRIPTION("Chapter 13 lab: a slab cache and a mempool");
MODULE_LICENSE("GPL");
