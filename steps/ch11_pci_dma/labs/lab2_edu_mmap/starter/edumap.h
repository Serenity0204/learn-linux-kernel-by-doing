/* SPDX-License-Identifier: GPL-2.0 */
/* What the driver and user programs share. */
#ifndef EDUMAP_H
#define EDUMAP_H

#include <linux/ioctl.h>
#include <linux/types.h>

/* mmap: the offset, counted in pages, picks what is mapped */
#define EDUM_PGOFF_REGS	0	/* first page of BAR0, read only */
#define EDUM_PGOFF_BUF	1	/* the DMA buffer in RAM */

#define EDUM_SIZE	4096	/* of the DMA buffer and of the card's buffer */

/* dir */
#define EDUM_TO_CARD	0	/* RAM to card */
#define EDUM_FROM_CARD	1	/* card to RAM */

/* One transfer between the mapped buffer and the card's buffer. */
struct edum_xfer {
	__u32 dir;
	__u32 buf_off;		/* offset in the mapped buffer */
	__u32 card_off;		/* offset in the card's buffer */
	__u32 len;
};

#define EDUM_IOC_XFER	_IOW('E', 1, struct edum_xfer)	/* and wait */
#define EDUM_IOC_SUBMIT	_IOW('E', 2, struct edum_xfer)	/* do not wait */

#endif
