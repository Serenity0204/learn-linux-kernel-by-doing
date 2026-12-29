// SPDX-License-Identifier: GPL-2.0
/*
 * One slab is one page: a header, then objects of one size. A free object
 * holds the pointer to the next free object in its first bytes.
 */
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/percpu.h>
#include <linux/slab.h>
#include "minislab.h"

/* at the start of every slab page */
struct ms_slab {
	struct list_head node;	/* on partial or full */
	void *freelist;		/* first free object in this page */
	unsigned int inuse;	/* objects handed out, to users or CPUs */
};

/* free objects that belong to one CPU: no lock needed */
struct ms_cpu {
	void *freelist;
	unsigned int count;
};

struct ms_cache {
	spinlock_t lock;		/* the two lists and the slabs */
	struct list_head partial;	/* slabs with a free object */
	struct list_head full;
	unsigned int nr_empty;		/* slabs on partial with inuse == 0 */
	unsigned int size;
	unsigned int per_slab;
	struct ms_cpu __percpu *cpu;
};

#define HEADER	ALIGN(sizeof(struct ms_slab), 8)

static void push(void **list, void *obj)
{
	*(void **)obj = *list;
	*list = obj;
}

static void *pop(void **list)
{
	void *obj = *list;

	if (obj)
		*list = *(void **)obj;
	return obj;
}

static struct ms_slab *new_slab(struct ms_cache *cache)
{
	unsigned long page = ms_get_page();
	struct ms_slab *slab = (struct ms_slab *)page;

	if (!page)
		return NULL;
	slab->freelist = NULL;
	slab->inuse = 0;
	/* push from the end, so that the first object comes out first */
	for (int i = cache->per_slab - 1; i >= 0; i--)
		push(&slab->freelist, (void *)page + HEADER + i * cache->size);
	list_add(&slab->node, &cache->partial);
	cache->nr_empty++;
	return slab;
}

/* One object from the slabs. The caller holds the lock. */
static void *slab_get(struct ms_cache *cache)
{
	struct ms_slab *slab;
	void *obj;

	slab = list_first_entry_or_null(&cache->partial, struct ms_slab, node);
	if (!slab) {
		slab = new_slab(cache);
		if (!slab)
			return NULL;
	}
	if (!slab->inuse)
		cache->nr_empty--;
	obj = pop(&slab->freelist);
	slab->inuse++;
	if (!slab->freelist)
		list_move(&slab->node, &cache->full);
	return obj;
}

/* One object back to its slab. The caller holds the lock. */
static void slab_put(struct ms_cache *cache, void *obj)
{
	/* the header is at the start of the page the object is in */
	struct ms_slab *slab = (void *)((unsigned long)obj & PAGE_MASK);

	if (!slab->freelist)	/* it was full */
		list_move(&slab->node, &cache->partial);
	push(&slab->freelist, obj);
	if (--slab->inuse)
		return;
	/* keep one empty slab, give the others back */
	if (cache->nr_empty) {
		list_del(&slab->node);
		ms_put_page((unsigned long)slab);
	} else {
		cache->nr_empty++;
		list_move_tail(&slab->node, &cache->partial);
	}
}

void *ms_alloc(struct ms_cache *cache)
{
	struct ms_cpu *cpu;
	unsigned long flags, lflags;
	void *obj;

	/* interrupts off: we stay on this CPU and nobody else touches cpu */
	local_irq_save(flags);
	cpu = this_cpu_ptr(cache->cpu);
	if (!cpu->freelist) {
		ms_lock(&cache->lock, lflags);
		while (cpu->count < MS_BATCH) {
			/* a new page only if we would return nothing */
			if (cpu->count && list_empty(&cache->partial))
				break;
			obj = slab_get(cache);
			if (!obj)
				break;
			push(&cpu->freelist, obj);
			cpu->count++;
		}
		ms_unlock(&cache->lock, lflags);
	}
	obj = pop(&cpu->freelist);
	if (obj)
		cpu->count--;
	local_irq_restore(flags);
	return obj;
}

/* Returns objects of one CPU to their slabs until only keep are left. */
static void flush(struct ms_cache *cache, struct ms_cpu *cpu, unsigned int keep)
{
	unsigned long flags;

	ms_lock(&cache->lock, flags);
	while (cpu->count > keep) {
		slab_put(cache, pop(&cpu->freelist));
		cpu->count--;
	}
	ms_unlock(&cache->lock, flags);
}

void ms_free(struct ms_cache *cache, void *obj)
{
	struct ms_cpu *cpu;
	unsigned long flags;

	local_irq_save(flags);
	cpu = this_cpu_ptr(cache->cpu);
	push(&cpu->freelist, obj);
	if (++cpu->count > 2 * MS_BATCH)
		flush(cache, cpu, MS_BATCH);
	local_irq_restore(flags);
}

void ms_shrink(struct ms_cache *cache)
{
	struct ms_slab *slab, *next;
	unsigned long flags;
	int i;

	/* nobody else is using the cache, so other CPUs' lists are ours */
	for_each_possible_cpu(i)
		flush(cache, per_cpu_ptr(cache->cpu, i), 0);

	ms_lock(&cache->lock, flags);
	list_for_each_entry_safe(slab, next, &cache->partial, node) {
		if (slab->inuse)
			continue;
		list_del(&slab->node);
		ms_put_page((unsigned long)slab);
		cache->nr_empty--;
	}
	ms_unlock(&cache->lock, flags);
}

struct ms_cache *ms_create(unsigned int size)
{
	struct ms_cache *cache;

	if (size < sizeof(void *) || size > 1024)
		return NULL;
	cache = kzalloc(sizeof(*cache), GFP_KERNEL);
	if (!cache)
		return NULL;
	cache->cpu = alloc_percpu(struct ms_cpu);
	if (!cache->cpu) {
		kfree(cache);
		return NULL;
	}
	spin_lock_init(&cache->lock);
	INIT_LIST_HEAD(&cache->partial);
	INIT_LIST_HEAD(&cache->full);
	cache->size = ALIGN(size, 8);
	cache->per_slab = (PAGE_SIZE - HEADER) / cache->size;
	return cache;
}

unsigned int ms_destroy(struct ms_cache *cache)
{
	struct ms_slab *slab, *next;
	unsigned int leaked = 0;

	ms_shrink(cache);
	/* whatever is left still has objects out */
	list_splice_init(&cache->full, &cache->partial);
	list_for_each_entry_safe(slab, next, &cache->partial, node) {
		leaked += slab->inuse;
		list_del(&slab->node);
		ms_put_page((unsigned long)slab);
	}
	free_percpu(cache->cpu);
	kfree(cache);
	return leaked;
}
