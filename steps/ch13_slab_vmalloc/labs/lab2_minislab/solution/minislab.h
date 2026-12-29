/* SPDX-License-Identifier: GPL-2.0 */
/* A small slab allocator. slab.c implements it, harness.c tests it. */
#ifndef MINISLAB_H
#define MINISLAB_H

#include <linux/spinlock.h>
#include <linux/atomic.h>

/* a CPU takes and returns free objects in batches of this many */
#define MS_BATCH	16

struct ms_cache;

/* ---- what slab.c provides ---- */

/* A cache of objects of one size, 8 <= size <= 1024. NULL on failure. */
struct ms_cache *ms_create(unsigned int size);
/* Gives all pages back. Returns how many objects were never freed. */
unsigned int ms_destroy(struct ms_cache *cache);
/* NULL on failure. May be called with interrupts off. */
void *ms_alloc(struct ms_cache *cache);
void ms_free(struct ms_cache *cache, void *obj);
/* Empties all CPUs' lists and frees empty slabs. Nobody else uses the cache. */
void ms_shrink(struct ms_cache *cache);

/* ---- what harness.c provides: use these, they are counted ---- */

/* One page, or 0. Does not sleep. */
unsigned long ms_get_page(void);
void ms_put_page(unsigned long addr);

extern atomic_long_t ms_lock_count;

/* spin_lock_irqsave() on a cache lock */
#define ms_lock(lock, flags)				\
	do {						\
		atomic_long_inc(&ms_lock_count);	\
		spin_lock_irqsave(lock, flags);		\
	} while (0)

#define ms_unlock(lock, flags)	spin_unlock_irqrestore(lock, flags)

#endif
