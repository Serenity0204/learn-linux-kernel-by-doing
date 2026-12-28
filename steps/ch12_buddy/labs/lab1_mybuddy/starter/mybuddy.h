/* SPDX-License-Identifier: GPL-2.0 */
/* The interface between the harness (given) and your allocator (mybuddy.c). */
#ifndef MYBUDDY_H
#define MYBUDDY_H

#include <linux/mm.h>
#include <linux/seq_file.h>

#define MB_MAX_ORDER	10
#define MB_MAX_PAGES	BIT(MB_MAX_ORDER)

/*
 * Forget everything and manage the 1 << order pages starting at @base
 * (order <= MB_MAX_ORDER, @base is aligned to 1 << order pages).
 */
void mb_init(struct page *base, unsigned int order);

/* The first page of a free block of 1 << order pages, or NULL. */
struct page *mb_alloc(unsigned int order);

/* 0, or -EINVAL (nothing changed) if this is not an allocated block. */
int mb_free(struct page *page, unsigned int order);

/*
 * Store the offsets (in pages, from the base) of the free blocks of @order
 * into @offs, at most @max of them, and return how many there are.
 */
int mb_free_blocks(unsigned int order, unsigned int *offs, int max);

/* Print the state, see the README of the lab for the format. */
void mb_show(struct seq_file *m);

#endif
