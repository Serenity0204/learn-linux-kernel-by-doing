// SPDX-License-Identifier: GPL-2.0
/* lkd_echo(2): copy bytes from user space and back, optionally upper case. */
#include <linux/ctype.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/syscalls.h>
#include <linux/uaccess.h>
#include <linux/lkd_echo.h>

#define LKD_ECHO_MAX_LEN	4096
#define LKD_ECHO_MAX_REPEAT	16

/*
 * TODO(1): define the system call with SYSCALL_DEFINE2(), and wire it up in
 *          the kernel tree (the README lists the five files).
 * TODO(2): check the size, copy the struct, check the flags.
 * TODO(3): copy the input in, change it, copy it out.
 * TODO(4): the field "repeat".
 */
