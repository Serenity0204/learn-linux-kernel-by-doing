/* SPDX-License-Identifier: GPL-2.0 */
#ifndef CONSUME_H
#define CONSUME_H

#include "ring.h"

/* Take the oldest record out of the ring. Returns 0 if the ring is empty. */
static inline int ring_pop(struct lkdr_hdr *hdr, const struct lkdr_rec *slots,
			   struct lkdr_rec *out)
{
	/*
	 * TODO(5): read head, copy slots[tail % LKDR_NSLOTS] to *out, then
	 * publish the new tail. Think about which access needs which order.
	 */
	return 0;
}

#endif
