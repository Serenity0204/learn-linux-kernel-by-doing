/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by the module and the test program. */
#ifndef PTREAD_H
#define PTREAD_H

#include <linux/ioctl.h>
#include <linux/types.h>

struct ptread_req {
	__u64 va;	/* in: an address inside a VMA */
	__s32 pid;	/* in */
	__u32 pad;
	__u64 pte;	/* out: the raw level 3 descriptor */
};

#define PTREAD_IOC_GET _IOWR('p', 5, struct ptread_req)

#endif
