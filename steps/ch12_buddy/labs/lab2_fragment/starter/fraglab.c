// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 12/2: make external fragmentation, look at it and live with it.
 *
 * debugfs files in /sys/kernel/debug/fraglab:
 *   report  one line for every zone
 *   cmd     "fragment", "release", "buffer", "atomic"
 *   result  what the last command did
 */
#include <linux/debugfs.h>
#include <linux/gfp.h>
#include <linux/mm.h>
#include <linux/mmzone.h>
#include <linux/module.h>
#include <linux/seq_file.h>
#include <linux/timer.h>
#include <linux/vmalloc.h>
#include <linux/vmstat.h>

#define CHUNK_ORDER	4		/* a "large" block: 16 pages */
#define BUFFER_ORDER	10		/* 4 MiB */
#define KEEP_FREE	2048		/* pages that fragment() leaves alone */

static LIST_HEAD(held);			/* the pages we keep */
static unsigned long nr_held;
static DEFINE_MUTEX(cmd_lock);
static char result[128];
static struct dentry *dir;

/* How many blocks of CHUNK_ORDER could be cut from the free blocks? */
static unsigned long __maybe_unused zone_chunks(struct zone *zone)
{
	/* TODO(1): use zone->free_area[].nr_free */
	return 0;
}

static int report_show(struct seq_file *m, void *unused)
{
	/*
	 * TODO(1): for every populated zone of every online node, one line:
	 * "node %d zone %s min %lu low %lu high %lu chunks %lu\n"
	 * (watermarks in pages)
	 */
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(report);

static void release(void)
{
	struct page *page, *next;

	list_for_each_entry_safe(page, next, &held, lru) {
		list_del(&page->lru);
		__free_page(page);
		cond_resched();
	}
	nr_held = 0;
}

/* Take nearly all free memory page by page, then give back every even page. */
static void fragment(void)
{
	/*
	 * TODO(2): allocate single pages onto &held (use page->lru) until only
	 * KEEP_FREE pages are free, counting them in nr_held. Then free those
	 * with an even page frame number.
	 */
	snprintf(result, sizeof(result), "held %lu\n", nr_held);
}

/* A large buffer that does not insist on contiguous pages. */
static void buffer(void)
{
	/*
	 * TODO(3): try 1 << BUFFER_ORDER contiguous pages without trying hard
	 * and without a warning; if there are none, use vmalloc(). Fill the
	 * buffer, free it, and set result to "pages\n" or "vmalloc\n".
	 */
}

/* Runs in softirq context: nothing here may sleep. */
static void atomic_fn(struct timer_list *t)
{
	/* TODO(5): is this the right mask for a timer callback? */
	struct page *page = alloc_page(GFP_KERNEL);

	if (page)
		__free_page(page);
	snprintf(result, sizeof(result), "atomic %s\n", page ? "ok" : "failed");
}

static DEFINE_TIMER(atomic_timer, atomic_fn);

static ssize_t cmd_write(struct file *file, const char __user *ubuf,
			 size_t len, loff_t *ppos)
{
	char buf[16] = "";

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;

	mutex_lock(&cmd_lock);
	result[0] = '\0';
	if (sysfs_streq(buf, "fragment")) {
		release();
		fragment();
	} else if (sysfs_streq(buf, "release")) {
		release();
	} else if (sysfs_streq(buf, "buffer")) {
		buffer();
	} else if (sysfs_streq(buf, "atomic")) {
		mod_timer(&atomic_timer, jiffies + 1);
		while (timer_pending(&atomic_timer))
			schedule_timeout_uninterruptible(1);
		timer_delete_sync(&atomic_timer);
	} else {
		len = -EINVAL;
	}
	mutex_unlock(&cmd_lock);
	return len;
}

static int result_show(struct seq_file *m, void *unused)
{
	seq_puts(m, result);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(result);

static const struct file_operations cmd_fops = {
	.owner = THIS_MODULE,
	.write = cmd_write,
};

static int __init fraglab_init(void)
{
	dir = debugfs_create_dir("fraglab", NULL);
	debugfs_create_file("report", 0444, dir, NULL, &report_fops);
	debugfs_create_file("cmd", 0200, dir, NULL, &cmd_fops);
	debugfs_create_file("result", 0444, dir, NULL, &result_fops);
	return 0;
}

static void __exit fraglab_exit(void)
{
	debugfs_remove(dir);
	timer_delete_sync(&atomic_timer);
	release();
}

module_init(fraglab_init);
module_exit(fraglab_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 12/2: make fragmentation and live with it");
