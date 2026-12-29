// SPDX-License-Identifier: GPL-2.0
/* Send path: every packet needs a free slot in the ring. */
#include <linux/errno.h>

#include "mininic.h"

void tx_init(struct tx_ring *tx, int slots)
{
	atomic_set(&tx->free, slots);
}

int tx_free_slots(struct tx_ring *tx)
{
	return atomic_read(&tx->free);
}

/*
 * Called for every packet to send: process context, several CPUs at once.
 * Returns -EBUSY when the ring is full. The card must only be given a packet
 * that has a slot.
 */
int tx_send(struct tx_ring *tx)
{
	/* check and take in one step: the slot is ours before we use it */
	if (atomic_dec_if_positive(&tx->free) < 0)
		return -EBUSY;

	hw_write_desc();
	return 0;
}

/* Called by the interrupt handler when the card has sent one packet. */
void tx_complete(struct tx_ring *tx)
{
	atomic_inc(&tx->free);
}
