/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by the driver and the user programs. */
#ifndef LKD_RING_H
#define LKD_RING_H

#include <linux/ioctl.h>
#include <linux/types.h>

/* page 0: the header; pages 1..4: the slots */
#define LKDR_NPAGES	5
#define LKDR_NSLOTS	256		/* a power of two */

struct lkdr_hdr {
	__u32 head;		/* records produced; only the kernel writes it */
	__u32 pad[15];		/* head and tail in different cache lines */
	__u32 tail;		/* records consumed; only user space writes it */
	__u32 nslots;
	__u32 slot_size;
};

struct lkdr_rec {
	__u32 seq;
	__u32 square;		/* seq * seq, so a torn record is noticed */
	char text[56];
};

/* produce records until the ring is full; returns how many */
#define LKDR_FILL	_IO('r', 1)

#endif
