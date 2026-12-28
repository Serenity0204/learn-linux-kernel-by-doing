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
static unsigned long zone_chunks(struct zone *zone)
{
	unsigned long n = 0;
	int o;

	for (o = CHUNK_ORDER; o < NR_PAGE_ORDERS; o++) {
		/* no zone->lock: a statistic, a stale value is fine */
		unsigned long nr = data_race(zone->free_area[o].nr_free);

		n += nr << (o - CHUNK_ORDER);
	}
	return n;
}

static int report_show(struct seq_file *m, void *unused)
{
	struct zone *zone;
	int nid, i;

	for_each_online_node(nid) {
		for (i = 0; i < MAX_NR_ZONES; i++) {
			zone = &NODE_DATA(nid)->node_zones[i];
			if (!populated_zone(zone))
				continue;
			seq_printf(m, "node %d zone %s min %lu low %lu high %lu chunks %lu\n",
				   nid, zone->name, min_wmark_pages(zone),
				   low_wmark_pages(zone),
				   high_wmark_pages(zone), zone_chunks(zone));
		}
	}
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
	struct page *page, *next;
	unsigned long freed = 0;

	while (global_zone_page_state(NR_FREE_PAGES) > KEEP_FREE) {
		page = alloc_page(GFP_KERNEL | __GFP_NORETRY | __GFP_NOWARN);
		if (!page)
			break;
		list_add(&page->lru, &held);
		nr_held++;
		cond_resched();
	}
	/*
	 * The buddy of an even page is odd and stays: no merging. Free the even
	 * ones: after an empty pageblock the free scanner of compaction looks
	 * at every 2nd, 4th, ... page only, and would never see odd ones.
	 */
	list_for_each_entry_safe(page, next, &held, lru) {
		if (page_to_pfn(page) & 1)
			continue;
		list_del(&page->lru);
		__free_page(page);
		nr_held--;
		freed++;
	}
	snprintf(result, sizeof(result), "held %lu freed %lu\n", nr_held, freed);
}

/* A large buffer that does not insist on contiguous pages. */
static void buffer(void)
{
	unsigned long size = PAGE_SIZE << BUFFER_ORDER;
	struct page *page;
	void *p;

	page = alloc_pages(GFP_KERNEL | __GFP_NORETRY | __GFP_NOWARN,
			   BUFFER_ORDER);
	if (page) {
		memset(page_address(page), 0x5a, size);
		__free_pages(page, BUFFER_ORDER);
		strscpy(result, "pages\n");
		return;
	}
	p = vmalloc(size);
	if (!p) {
		strscpy(result, "failed\n");
		return;
	}
	memset(p, 0x5a, size);
	vfree(p);
	strscpy(result, "vmalloc\n");
}

/* Runs in softirq context: nothing here may sleep. */
static void atomic_fn(struct timer_list *t)
{
	struct page *page = alloc_page(GFP_ATOMIC);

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
