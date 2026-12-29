/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/* Lab 15/2: what the driver and the test program share. */
#ifndef LAZYBUF_H
#define LAZYBUF_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define LAZY_PAGES 64

struct lazy_stat {
	__u32 allocated;	/* pages the driver holds now */
	__u32 faults;		/* calls of ->fault() so far */
};

#define LAZY_STAT	_IOR('z', 1, struct lazy_stat)
/* bit i set: page i was written since the previous LAZY_COLLECT */
#define LAZY_COLLECT	_IOR('z', 2, __u64)

#endif
