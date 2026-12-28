// SPDX-License-Identifier: GPL-2.0
/* Allocates blocks of several orders and shows what the buddy system did. */
#define pr_fmt(fmt) "buddydemo: " fmt

#include <linux/gfp.h>
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/mmzone.h>
#include <linux/module.h>

static void show_block(unsigned int order)
{
	struct page *page = alloc_pages(GFP_KERNEL, order);
	unsigned long pfn;

	if (!page)
		return;
	pfn = page_to_pfn(page);
	pr_info("order %u: pfn 0x%lx buddy 0x%lx phys %pa node %d zone %s virt %px\n",
		order, pfn, pfn ^ (1UL << order),
		&(phys_addr_t){ page_to_phys(page) }, page_to_nid(page),
		page_zone(page)->name, page_address(page));
	__free_pages(page, order);
}

static void snapshot(struct zone *zone, unsigned long *nr)
{
	unsigned long flags;
	int o;

	spin_lock_irqsave(&zone->lock, flags);
	for (o = 0; o < NR_PAGE_ORDERS; o++)
		nr[o] = zone->free_area[o].nr_free;
	spin_unlock_irqrestore(&zone->lock, flags);
}

static void print_counts(const char *what, const unsigned long *nr)
{
	char line[128];
	int o, len = 0;

	for (o = 0; o < NR_PAGE_ORDERS; o++)
		len += scnprintf(line + len, sizeof(line) - len, "%5lu", nr[o]);
	pr_info("%-12s%s\n", what, line);
}

/*
 * Orders above PAGE_ALLOC_COSTLY_ORDER bypass the per-CPU lists, so the
 * free lists of the zone change at once.
 */
static void split_and_merge(unsigned int order)
{
	unsigned long before[NR_PAGE_ORDERS], during[NR_PAGE_ORDERS];
	unsigned long after[NR_PAGE_ORDERS];
	struct zone *zone;
	struct page *page;

	page = alloc_pages(GFP_KERNEL, order);
	if (!page)
		return;
	zone = page_zone(page);
	__free_pages(page, order);

	snapshot(zone, before);
	page = alloc_pages(GFP_KERNEL, order);
	if (!page)
		return;
	snapshot(zone, during);
	__free_pages(page, order);
	snapshot(zone, after);

	pr_info("free blocks of zone %s, order 0..%d, around one order-%u block:\n",
		zone->name, MAX_PAGE_ORDER, order);
	print_counts("before", before);
	print_counts("allocated", during);
	print_counts("freed", after);
}

static int __init buddydemo_init(void)
{
	pr_info("PAGE_SIZE %lu, sizeof(struct page) %zu, MAX_PAGE_ORDER %d, pageblock_order %d\n",
		PAGE_SIZE, sizeof(struct page), MAX_PAGE_ORDER, pageblock_order);
	show_block(0);
	show_block(3);
	show_block(MAX_PAGE_ORDER);
	split_and_merge(4);
	return 0;
}

static void __exit buddydemo_exit(void)
{
}

module_init(buddydemo_init);
module_exit(buddydemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Look at what alloc_pages() returns");
