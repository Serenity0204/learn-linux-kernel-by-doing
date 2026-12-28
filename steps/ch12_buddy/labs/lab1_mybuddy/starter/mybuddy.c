// SPDX-License-Identifier: GPL-2.0
/* Your buddy system. This is the only file you have to change. */
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/string.h>

#include "mybuddy.h"

/*
 * One record for every page of the area. Only the record of the first page
 * of a block says something about the block.
 */
struct mb_meta {
	struct list_head node;	/* on free_list[order] while free */
	u8 state;		/* TODO(1): which states do you need? */
	u8 order;
};

static struct mb_meta meta[MB_MAX_PAGES];
static struct list_head free_list[MB_MAX_ORDER + 1];
static struct page *mb_base;
static unsigned int mb_top;

void mb_init(struct page *base, unsigned int order)
{
	int i;

	mb_base = base;
	mb_top = order;
	memset(meta, 0, sizeof(meta));
	for (i = 0; i <= MB_MAX_ORDER; i++)
		INIT_LIST_HEAD(&free_list[i]);
	/* TODO(1): put the whole area on the right free list */
}

struct page *mb_alloc(unsigned int order)
{
	/* TODO(2): find the smallest free block that fits, split it */
	/* TODO(5): what if two CPUs are here at once? */
	return NULL;
}

int mb_free(struct page *page, unsigned int order)
{
	/* TODO(4): refuse what is not an allocated block of this order */
	/* TODO(3): merge with the buddy as long as you can */
	return -EINVAL;
}

int mb_free_blocks(unsigned int order, unsigned int *offs, int max)
{
	/* TODO(1): walk free_list[order] */
	return 0;
}

void mb_show(struct seq_file *m)
{
	/* TODO(6): the "counts:" line and one "order N:" line per list */
}
