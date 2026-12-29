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
static atomic_long_t __maybe_unused nr_count_calls, nr_scan_calls, nr_freed;
static struct shrinker * __maybe_unused shrinker;

/*
 * TODO(5): the count_objects callback: how many objects could be freed now?
 * TODO(6): the scan_objects callback: free up to sc->nr_to_scan unpinned
 *	    objects, oldest first, and return how many you freed.  Mind what
 *	    fill_write() does with the lock.
 */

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

	/* TODO(5): shrinker_alloc(), set the callbacks, shrinker_register() */

	dir = debugfs_create_dir("objcache", NULL);
	debugfs_create_file("fill", 0200, dir, NULL, &fill_fops);
	debugfs_create_file("pin", 0200, dir, NULL, &pin_fops);
	debugfs_create_file("stats", 0400, dir, NULL, &stats_fops);
	return 0;
}

static void __exit objcache_exit(void)
{
	debugfs_remove_recursive(dir);
	/* TODO(5): give the shrinker back.  Before or after freeing the objects? */
	drop_all();
	kmem_cache_destroy(obj_cache);
}

module_init(objcache_init);
module_exit(objcache_exit);
MODULE_DESCRIPTION("a cache that gives memory back through a shrinker");
MODULE_LICENSE("GPL");
