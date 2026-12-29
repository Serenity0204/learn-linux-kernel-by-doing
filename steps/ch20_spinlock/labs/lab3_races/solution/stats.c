// SPDX-License-Identifier: GPL-2.0
/* Receive statistics, as shown by "ip -s link". */
#include "mininic.h"

void rx_init(struct rx_stats *s)
{
	atomic64_set(&s->packets, 0);
	atomic64_set(&s->bytes, 0);
}

/*
 * Called once per received packet:
 *  - by the poll thread of each receive queue (process context, one per CPU),
 *  - by the hard interrupt handler, for packets that arrived with an error.
 */
void rx_account(struct rx_stats *s)
{
	/*
	 * Threads and an interrupt come here: each addition must be one
	 * indivisible step. The two counters may be out of step for a moment,
	 * which is fine for statistics.
	 */
	atomic64_add(hw_read_len(), &s->bytes);
	atomic64_inc(&s->packets);
}

u64 rx_packets(struct rx_stats *s)
{
	return atomic64_read(&s->packets);
}

u64 rx_bytes(struct rx_stats *s)
{
	return atomic64_read(&s->bytes);
}
