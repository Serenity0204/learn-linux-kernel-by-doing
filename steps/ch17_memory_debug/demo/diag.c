// SPDX-License-Identifier: GPL-2.0
/*
 * Chapter 17 demo: memory that grows, and a use-after-free for KFENCE.
 *   insmod diag.ko objects=20000     keep that many 192-byte objects
 *   insmod diag.ko pages=2000        keep that many pages
 *   insmod diag.ko uaf=2000          free, then read, that many times
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/delay.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/slab.h>

static int objects, pages, uaf;
module_param(objects, int, 0444);
module_param(pages, int, 0444);
module_param(uaf, int, 0444);

struct record {
	struct list_head node;
	char data[176];
};

static LIST_HEAD(records);
static LIST_HEAD(held_pages);

static noinline int cache_reply(void)
{
	struct record *r = kmalloc(sizeof(*r), GFP_KERNEL);

	if (!r)
		return -ENOMEM;
	list_add(&r->node, &records);
	return 0;
}

static noinline int ring_grow(void)
{
	struct page *page = alloc_page(GFP_KERNEL);

	if (!page)
		return -ENOMEM;
	list_add(&page->lru, &held_pages);
	return 0;
}

static noinline int read_after_free(void)
{
	u8 *p = kmalloc(100, GFP_KERNEL);

	if (!p)
		return -ENOMEM;
	p[0] = 1;
	kfree(p);
	/* the bug: only KFENCE's objects notice it on this kernel */
	return READ_ONCE(p[0]);
}

static void diag_free(void)
{
	struct record *r, *tmp;
	struct page *page, *next;

	list_for_each_entry_safe(r, tmp, &records, node)
		kfree(r);
	list_for_each_entry_safe(page, next, &held_pages, lru)
		__free_page(page);
}

static int __init diag_init(void)
{
	int i, ret = 0;

	for (i = 0; i < objects && !ret; i++)
		ret = cache_reply();
	for (i = 0; i < pages && !ret; i++)
		ret = ring_grow();
	for (i = 0; i < uaf; i++) {
		read_after_free();
		usleep_range(500, 1000);
	}
	if (ret)
		diag_free();
	return ret;
}

static void __exit diag_exit(void)
{
	diag_free();
}

module_init(diag_init);
module_exit(diag_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 17: watching memory grow");
