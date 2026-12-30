/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_LKD_ECHO_H
#define _UAPI_LINUX_LKD_ECHO_H

#include <linux/types.h>

#define LKD_ECHO_UPPER		0x1ULL		/* turn a-z into A-Z */

/*
 * The argument of lkd_echo(2). New fields go at the end, and the value 0
 * in a new field means "behave as before".
 */
struct lkd_echo_args {
	__aligned_u64 flags;
	__aligned_u64 src;		/* pointer to the input bytes */
	__aligned_u64 dst;		/* pointer to the output buffer */
	__u32 src_len;
	__u32 dst_len;
	__aligned_u64 repeat;		/* since version 1: 0 or 1 means once */
};

#define LKD_ECHO_ARGS_SIZE_VER0	32
#define LKD_ECHO_ARGS_SIZE_VER1	40

#endif /* _UAPI_LINUX_LKD_ECHO_H */
