/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by the module and the test program. */
#ifndef PTWALK_H
#define PTWALK_H

#include <linux/ioctl.h>
#include <linux/types.h>

/* where the walk ended */
enum ptw_status {
	PTW_MAPPED,	/* a valid page or block descriptor */
	PTW_NONE,	/* an entry that is all zeros */
	PTW_NOT_VALID,	/* an entry with contents, but bit 0 is clear */
	PTW_NO_VMA,	/* user address outside every VMA: no table was read */
};

struct ptw_req {
	/* in */
	__u64 va;
	__s32 pid;	/* ignored for kernel addresses */
	/* out */
	__u32 status;	/* enum ptw_status */
	__u32 level;	/* 0..3: the level of the last entry read */
	__u32 present;	/* pte_present() of a level 3 entry, else 0 */
	__u32 idx[4];	/* the index into the table of each level */
	__u32 offset;	/* offset inside a 4 KiB page */
	__u32 pad;
	__u64 desc[4];	/* the raw descriptor read at each level */
	__u64 pa;	/* physical address, if status is PTW_MAPPED */
	__u64 size;	/* bytes mapped by the last descriptor, if PTW_MAPPED */
};

#define PTW_IOC_WALK _IOWR('p', 4, struct ptw_req)

#endif
