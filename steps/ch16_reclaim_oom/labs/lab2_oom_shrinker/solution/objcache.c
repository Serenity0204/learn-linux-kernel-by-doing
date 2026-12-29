// SPDX-License-Identifier: GPL-2.0
/*
 * objcache: a cache of 512-byte objects, oldest first on an LRU list.  Objects
 * that are in use ("pinned") must stay; the others are only worth keeping while
 * memory is plentiful, so a shrinker gives them back.
 *
 * /sys/kernel/debug/objcache/
 *   fill   write N: add N objects
 *   pin    write N: pin the N oldest objects
 *   stats  objects, pinned, id of the oldest unpinned object, shrinker calls
 */
#include <linux/debugfs.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/seq_file.h>
#include <linux/shrinker.h>
#include <linux/slab.h>

#define OBJ_SIZE 512

struct obj {
	struct list_head lru;
	unsigned long id;
	bool pinned;
	char data[];
};

static struct kmem_cache *obj_cache;
static struct dentry *dir;
static LIST_HEAD(lru);			/* oldest first */
static DEFINE_MUTEX(lock);		/* protects the list and the numbers */
static unsigned long nr_objects, nr_pinned, next_id;
static atomic_long_t nr_count_calls, nr_scan_calls, nr_freed;
static struct shrinker *shrinker;

static unsigned long objcache_count(struct shrinker *s,
				    struct shrink_control *sc)
{
	/* no lock: an estimate is enough, and reclaim must not wait here */
	unsigned long n = READ_ONCE(nr_objects) - READ_ONCE(nr_pinned);

	atomic_long_inc(&nr_count_calls);
	return n ? n : SHRINK_EMPTY;
}

static unsigned long objcache_scan(struct shrinker *s,
				   struct shrink_control *sc)
{
	unsigned long freed = 0, scanned = 0, limit;
	struct obj *o, *tmp;

	atomic_long_inc(&nr_scan_calls);
	/*
	 * fill() allocates while it holds the lock, so we may be running inside
	 * that very allocation: sleeping on the lock would deadlock.
	 */
	if (!mutex_trylock(&lock))
		return SHRINK_STOP;
	limit = min(sc->nr_to_scan, nr_objects);
	list_for_each_entry_safe(o, tmp, &lru, lru) {
		if (scanned == limit)
			break;
		scanned++;
		if (o->pinned) {
			/* in use: look at others first next time */
			list_move_tail(&o->lru, &lru);
			continue;
		}
		list_del(&o->lru);
		kmem_cache_free(obj_cache, o);
		freed++;
	}
	WRITE_ONCE(nr_objects, nr_objects - freed);
	mutex_unlock(&lock);

	sc->nr_scanned = scanned;
	atomic_long_add(freed, &nr_freed);
	return freed;
}

static ssize_t fill_write(struct file *file, const char __user *buf,
			  size_t len, loff_t *pos)
{
	unsigned long n, i;
	int ret;

	ret = kstrtoul_from_user(buf, len, 0, &n);
	if (ret)
		return ret;

	mutex_lock(&lock);
	for (i = 0; i < n; i++) {
		struct obj *o = kmem_cache_zalloc(obj_cache, GFP_KERNEL);

		if (!o) {
			ret = -ENOMEM;
			break;
		}
		o->id = next_id++;
		list_add_tail(&o->lru, &lru);
		WRITE_ONCE(nr_objects, nr_objects + 1);
	}
	mutex_unlock(&lock);
	return ret ? ret : len;
}

static ssize_t pin_write(struct file *file, const char __user *buf,
			 size_t len, loff_t *pos)
{
	unsigned long n;
	struct obj *o;
	int ret;

	ret = kstrtoul_from_user(buf, len, 0, &n);
	if (ret)
		return ret;

	mutex_lock(&lock);
	list_for_each_entry(o, &lru, lru) {
		if (!n)
			break;
		if (o->pinned)
			continue;
		o->pinned = true;
		WRITE_ONCE(nr_pinned, nr_pinned + 1);
		n--;
	}
	mutex_unlock(&lock);
	return len;
}

static int stats_show(struct seq_file *m, void *unused)
{
	unsigned long oldest = 0;
	struct obj *o;

	mutex_lock(&lock);
	list_for_each_entry(o, &lru, lru) {
		if (!o->pinned) {
			oldest = o->id;
			break;
		}
	}
	seq_printf(m, "objects %lu\npinned %lu\noldest %lu\n",
		   nr_objects, nr_pinned, oldest);
	mutex_unlock(&lock);
	seq_printf(m, "count_calls %ld\nscan_calls %ld\nfreed %ld\n",
		   atomic_long_read(&nr_count_calls),
		   atomic_long_read(&nr_scan_calls),
		   atomic_long_read(&nr_freed));
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(stats);

static const struct file_operations fill_fops = {
	.owner = THIS_MODULE,
	.write = fill_write,
};

static const struct file_operations pin_fops = {
	.owner = THIS_MODULE,
	.write = pin_write,
};

static void drop_all(void)
{
	struct obj *o, *tmp;

	list_for_each_entry_safe(o, tmp, &lru, lru)
		kmem_cache_free(obj_cache, o);
}

static int __init objcache_init(void)
{
	obj_cache = kmem_cache_create("objcache", OBJ_SIZE, 0,
				      SLAB_RECLAIM_ACCOUNT, NULL);
	if (!obj_cache)
		return -ENOMEM;

	shrinker = shrinker_alloc(0, "objcache");
	if (!shrinker) {
		kmem_cache_destroy(obj_cache);
		return -ENOMEM;
	}
	shrinker->count_objects = objcache_count;
	shrinker->scan_objects = objcache_scan;
	shrinker_register(shrinker);

	dir = debugfs_create_dir("objcache", NULL);
	debugfs_create_file("fill", 0200, dir, NULL, &fill_fops);
	debugfs_create_file("pin", 0200, dir, NULL, &pin_fops);
	debugfs_create_file("stats", 0400, dir, NULL, &stats_fops);
	return 0;
}

static void __exit objcache_exit(void)
{
	debugfs_remove_recursive(dir);
	/* after this returns, no count or scan is running or will run */
	shrinker_free(shrinker);
	drop_all();
	kmem_cache_destroy(obj_cache);
}

module_init(objcache_init);
module_exit(objcache_exit);
MODULE_DESCRIPTION("a cache that gives memory back through a shrinker");
MODULE_LICENSE("GPL");
