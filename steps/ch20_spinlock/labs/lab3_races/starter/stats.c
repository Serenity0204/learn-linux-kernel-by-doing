// SPDX-License-Identifier: GPL-2.0
/* Receive statistics, as shown by "ip -s link". */
#include "mininic.h"

void rx_init(struct rx_stats *s)
{
	s->packets = 0;
	s->bytes = 0;
}

/*
 * Called once per received packet:
 *  - by the poll thread of each receive queue (process context, one per CPU),
 *  - by the hard interrupt handler, for packets that arrived with an error.
 */
void rx_account(struct rx_stats *s)
{
	u64 bytes = s->bytes;

	bytes += hw_read_len();
	s->bytes = bytes;
	s->packets++;
}

u64 rx_packets(struct rx_stats *s)
{
	return s->packets;
}

u64 rx_bytes(struct rx_stats *s)
{
	return s->bytes;
}
