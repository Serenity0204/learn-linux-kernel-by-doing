/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by the driver and the user programs. */
#ifndef LKD_PIN_H
#define LKD_PIN_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define LKDP_MAX_LEN	(4u << 20)

struct lkdp_buf {
	__u64 addr;		/* user address, need not be page aligned */
	__u64 len;		/* bytes */
	__u32 value;		/* byte to fill with (LKDP_FILL only) */
	__u32 pad;
};

/* pin, fill with value, unpin; returns the number of pages pinned */
#define LKDP_FILL	_IOW('p', 1, struct lkdp_buf)
/* pin and keep; returns the number of pages */
#define LKDP_REGISTER	_IOW('p', 2, struct lkdp_buf)
/* fill the registered buffer with the byte in arg */
#define LKDP_POKE	_IO('p', 3)
#define LKDP_UNREGISTER	_IO('p', 4)

#endif
