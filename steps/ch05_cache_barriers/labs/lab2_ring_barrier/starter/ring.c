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

		/* TODO(1): the consumer must not see the new head before the message */
		WRITE_ONCE(r->head, head + 1);
		return true;
	}
	return false;
}

/* Runs on the consumer's CPU only. */
noinline bool ring_pop(struct ring *r, struct msg *out)
{
	/* TODO(3): the message must not be read before head says it is there */
	unsigned int head = READ_ONCE(r->head);
	unsigned int tail = r->tail;
	struct msg *m;

	if (head == tail)
		return false;

	m = &r->slot[tail % RING_SLOTS];
	out->seq = m->seq;
	out->check = m->check;

	/* TODO(2): the producer must not reuse the slot before we have read it */
	WRITE_ONCE(r->tail, tail + 1);
	return true;
}
