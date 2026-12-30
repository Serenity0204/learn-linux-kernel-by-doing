// SPDX-License-Identifier: GPL-2.0
/*
 * Your three locks. Do not use spinlock_t, raw_spinlock_t or arch_spin_*().
 * The caller has already disabled preemption where that matters.
 */
#include <linux/percpu.h>
#include <linux/processor.h>

#include "mylock.h"

void tas_lock(struct tas_lock *l)
{
	while (atomic_xchg_acquire(&l->locked, 1)) {
		/* only read while it is taken: the line stays shared */
		while (atomic_read(&l->locked))
			cpu_relax();
	}
}

void tas_unlock(struct tas_lock *l)
{
	atomic_set_release(&l->locked, 0);
}

void ticket_lock(struct ticket_lock *l)
{
	int me = atomic_fetch_inc(&l->next);

	atomic_cond_read_acquire(&l->owner, VAL == me);
}

void ticket_unlock(struct ticket_lock *l)
{
	/* only the holder writes owner, so no atomic add is needed */
	atomic_set_release(&l->owner, atomic_read(&l->owner) + 1);
}

static DEFINE_PER_CPU(struct mcs_node, mcs_nodes);

void mcs_lock(struct mcs_lock *l)
{
	struct mcs_node *node = this_cpu_ptr(&mcs_nodes);
	struct mcs_node *prev;

	node->next = NULL;
	node->locked = 0;
	/* fully ordered: the node is initialized before others can see it */
	prev = xchg(&l->tail, node);
	if (!prev)
		return;
	WRITE_ONCE(prev->next, node);
	/* acquire: the critical section must not start before this */
	smp_cond_load_acquire(&node->locked, VAL);
}

void mcs_unlock(struct mcs_lock *l)
{
	struct mcs_node *node = this_cpu_ptr(&mcs_nodes);
	struct mcs_node *next = READ_ONCE(node->next);

	if (!next) {
		if (cmpxchg_release(&l->tail, node, NULL) == node)
			return;
		/* somebody swapped the tail but has not linked in yet */
		while (!(next = READ_ONCE(node->next)))
			cpu_relax();
	}
	/* release: the next owner sees everything we wrote */
	smp_store_release(&next->locked, 1);
}

bool ticket_trylock(struct ticket_lock *l)
{
	/* acquire on owner: that is the word ticket_unlock() releases */
	int owner = atomic_read_acquire(&l->owner);

	/* succeeds only if next still equals owner: nobody is in line */
	return atomic_cmpxchg_acquire(&l->next, owner, owner + 1) == owner;
}
