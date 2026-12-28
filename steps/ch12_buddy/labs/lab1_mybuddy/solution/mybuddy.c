// SPDX-License-Identifier: GPL-2.0
/* A small buddy system that manages pages it was handed by the harness. */
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/string.h>

#include "mybuddy.h"

enum mb_state {
	MB_TAIL,	/* not the first page of a block */
	MB_FREE,	/* first page of a free block */
	MB_USED,	/* first page of an allocated block */
};

struct mb_meta {
	struct list_head node;
	u8 state;
	u8 order;
};

static struct mb_meta meta[MB_MAX_PAGES];
static struct list_head free_list[MB_MAX_ORDER + 1];
static struct page *mb_base;
static unsigned int mb_top;
static DEFINE_SPINLOCK(mb_lock);

static void add_free(unsigned int off, unsigned int order)
{
	meta[off].state = MB_FREE;
	meta[off].order = order;
	list_add(&meta[off].node, &free_list[order]);
}

static void del_free(unsigned int off)
{
	list_del(&meta[off].node);
	meta[off].state = MB_TAIL;
}

void mb_init(struct page *base, unsigned int order)
{
	int i;

	spin_lock(&mb_lock);
	mb_base = base;
	mb_top = order;
	memset(meta, 0, sizeof(meta));
	for (i = 0; i <= MB_MAX_ORDER; i++)
		INIT_LIST_HEAD(&free_list[i]);
	add_free(0, order);
	spin_unlock(&mb_lock);
}

struct page *mb_alloc(unsigned int order)
{
	struct page *page = NULL;
	unsigned int off, o;

	spin_lock(&mb_lock);
	for (o = order; o <= mb_top; o++) {
		if (list_empty(&free_list[o]))
			continue;
		off = list_first_entry(&free_list[o], struct mb_meta, node) - meta;
		del_free(off);
		/* split: keep the lower half, free the upper half */
		while (o > order) {
			o--;
			add_free(off + (1U << o), o);
		}
		meta[off].state = MB_USED;
		meta[off].order = order;
		page = mb_base + off;
		break;
	}
	spin_unlock(&mb_lock);
	return page;
}

int mb_free(struct page *page, unsigned int order)
{
	unsigned long off;
	unsigned int buddy;
	int ret = -EINVAL;

	spin_lock(&mb_lock);
	/* a page before the base wraps around to a huge offset */
	off = page_to_pfn(page) - page_to_pfn(mb_base);
	if (off >= (1UL << mb_top) || meta[off].state != MB_USED ||
	    meta[off].order != order)
		goto out;

	meta[off].state = MB_TAIL;
	while (order < mb_top) {
		buddy = off ^ (1U << order);
		if (meta[buddy].state != MB_FREE || meta[buddy].order != order)
			break;
		del_free(buddy);
		off &= buddy;
		order++;
	}
	add_free(off, order);
	ret = 0;
out:
	spin_unlock(&mb_lock);
	return ret;
}

int mb_free_blocks(unsigned int order, unsigned int *offs, int max)
{
	struct mb_meta *m;
	int n = 0;

	spin_lock(&mb_lock);
	list_for_each_entry(m, &free_list[order], node) {
		if (n < max)
			offs[n] = m - meta;
		n++;
	}
	spin_unlock(&mb_lock);
	return n;
}

void mb_show(struct seq_file *m)
{
	unsigned int off, o, n;
	struct mb_meta *p;

	spin_lock(&mb_lock);
	seq_puts(m, "counts:");
	for (o = 0; o <= mb_top; o++) {
		n = 0;
		list_for_each_entry(p, &free_list[o], node)
			n++;
		seq_printf(m, " %u", n);
	}
	seq_putc(m, '\n');
	for (o = 0; o <= mb_top; o++) {
		if (list_empty(&free_list[o]))
			continue;
		seq_printf(m, "order %u:", o);
		/* walk the area, not the list: offsets come out ascending */
		for (off = 0; off < (1U << mb_top); off++)
			if (meta[off].state == MB_FREE && meta[off].order == o)
				seq_printf(m, " %u", off);
		seq_putc(m, '\n');
	}
	spin_unlock(&mb_lock);
}
