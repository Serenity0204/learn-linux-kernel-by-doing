// SPDX-License-Identifier: GPL-2.0
/*
 * Your slab allocator. The interface is in minislab.h.
 *
 * One slab is one page: your header at its start, then objects of one size.
 * A free object holds the pointer to the next free object in its first bytes.
 */
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/percpu.h>
#include <linux/slab.h>
#include "minislab.h"

/* TODO(3): struct ms_slab, the header of a slab page */

struct ms_cache {
	spinlock_t lock;
	unsigned int size;
	/* TODO(3), TODO(4): your lists.  TODO(6): the per-CPU part. */
};

struct ms_cache *ms_create(unsigned int size)
{
	/* TODO(3) */
	return NULL;
}

unsigned int ms_destroy(struct ms_cache *cache)
{
	/* TODO(3): give the pages back.  TODO(4): count what is still out. */
	return 0;
}

void *ms_alloc(struct ms_cache *cache)
{
	/* TODO(3): one slab.  TODO(4): many.  TODO(5): lock.  TODO(6): per CPU */
	return NULL;
}

void ms_free(struct ms_cache *cache, void *obj)
{
	/* TODO(3), TODO(4), TODO(5), TODO(6) */
}

void ms_shrink(struct ms_cache *cache)
{
	/* TODO(4): free the empty slabs.  TODO(6): empty the CPU lists first. */
}
