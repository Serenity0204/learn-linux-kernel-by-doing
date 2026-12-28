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
	/* TODO(1): atomically set locked to 1 until the old value was 0 */
}

void tas_unlock(struct tas_lock *l)
{
	/* TODO(1): give the lock back, with release ordering */
}

void ticket_lock(struct ticket_lock *l)
{
	/* TODO(2): take a ticket, then wait until owner reaches it */
}

void ticket_unlock(struct ticket_lock *l)
{
	/* TODO(2): call the next number */
}

/* TODO(3): one struct mcs_node for every CPU */

void mcs_lock(struct mcs_lock *l)
{
	/* TODO(3): join the queue; if not first, wait on your own node */
}

void mcs_unlock(struct mcs_lock *l)
{
	/* TODO(3): pass the lock to the next node, or empty the queue */
}

bool ticket_trylock(struct ticket_lock *l)
{
	/* TODO(4): take a ticket only if it would be served at once */
	return false;
}
