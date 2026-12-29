/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CONSUME_H
#define CONSUME_H

#include "ring.h"

/* Take the oldest record out of the ring. Returns 0 if the ring is empty. */
static inline int ring_pop(struct lkdr_hdr *hdr, const struct lkdr_rec *slots,
			   struct lkdr_rec *out)
{
	/* pairs with the producer's release: the record is complete */
	__u32 head = __atomic_load_n(&hdr->head, __ATOMIC_ACQUIRE);
	__u32 tail = hdr->tail;		/* only we write it */

	if (head == tail)
		return 0;
	*out = slots[tail % LKDR_NSLOTS];
	/* we are done with the slot before the producer may reuse it */
	__atomic_store_n(&hdr->tail, tail + 1, __ATOMIC_RELEASE);
	return 1;
}

#endif
