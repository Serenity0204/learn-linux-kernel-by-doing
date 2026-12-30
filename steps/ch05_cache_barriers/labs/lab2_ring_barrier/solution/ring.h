/* SPDX-License-Identifier: GPL-2.0 */
/*
 * A lock-free ring for one producer and one consumer.
 *
 * head counts the messages ever published, tail the messages ever consumed.
 * Only the producer writes head, only the consumer writes tail.
 */
#ifndef LKD_RING_H
#define LKD_RING_H

#include <linux/cache.h>
#include <linux/types.h>

#define RING_SLOTS	16	/* a power of two */

struct msg {
	u64 seq;
	u64 check;		/* always ~seq */
};

struct ring {
	/* Each index on its own cache line: no false sharing between them. */
	unsigned int head ____cacheline_aligned_in_smp;
	unsigned int tail ____cacheline_aligned_in_smp;
	struct msg slot[RING_SLOTS] ____cacheline_aligned_in_smp;
};

/* false: the ring is full */
bool ring_push(struct ring *r, u64 seq);
/* false: the ring is empty */
bool ring_pop(struct ring *r, struct msg *out);

#endif
