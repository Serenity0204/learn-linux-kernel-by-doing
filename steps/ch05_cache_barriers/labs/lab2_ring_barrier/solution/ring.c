// SPDX-License-Identifier: GPL-2.0
#include <linux/compiler.h>
#include <asm/barrier.h>
#include "ring.h"

/* Runs on the producer's CPU only. */
noinline bool ring_push(struct ring *r, u64 seq)
{
	unsigned int head = r->head;
	unsigned int tail = READ_ONCE(r->tail);
	struct msg *m;

	/* The slot is written only if tail says it is free. */
	if (head - tail < RING_SLOTS) {
		m = &r->slot[head % RING_SLOTS];
		m->seq = seq;
		m->check = ~seq;

		/* The message is complete before the consumer can see the new head. */
		smp_store_release(&r->head, head + 1);	/* pairs with ring_pop() */
		return true;
	}
	return false;
}

/* Runs on the consumer's CPU only. */
noinline bool ring_pop(struct ring *r, struct msg *out)
{
	/* Acquire: the message is read only after head says it is there. */
	unsigned int head = smp_load_acquire(&r->head);	/* pairs with ring_push() */
	unsigned int tail = r->tail;
	struct msg *m;

	if (head == tail)
		return false;

	m = &r->slot[tail % RING_SLOTS];
	out->seq = m->seq;
	out->check = m->check;

	/*
	 * The reads of the slot are done before the producer can see it free.
	 * The producer's control dependency on tail keeps its writes after that.
	 */
	smp_store_release(&r->tail, tail + 1);
	return true;
}
