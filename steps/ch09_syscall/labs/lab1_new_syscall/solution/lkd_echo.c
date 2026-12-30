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

SYSCALL_DEFINE2(lkd_echo, struct lkd_echo_args __user *, uargs, size_t, usize)
{
	struct lkd_echo_args args;
	char __user *dst;
	u64 repeat, i;
	char *buf;
	size_t n;
	long ret;

	BUILD_BUG_ON(offsetofend(struct lkd_echo_args, dst_len) !=
		     LKD_ECHO_ARGS_SIZE_VER0);
	BUILD_BUG_ON(sizeof(args) != LKD_ECHO_ARGS_SIZE_VER1);

	if (usize < LKD_ECHO_ARGS_SIZE_VER0)
		return -EINVAL;
	if (usize > PAGE_SIZE)
		return -E2BIG;
	/* One fetch: from here on only the kernel copy is used. */
	ret = copy_struct_from_user(&args, sizeof(args), uargs, usize);
	if (ret)
		return ret;

	if (args.flags & ~LKD_ECHO_UPPER)
		return -EINVAL;
	if (args.src_len > LKD_ECHO_MAX_LEN ||
	    args.repeat > LKD_ECHO_MAX_REPEAT)
		return -EINVAL;
	repeat = args.repeat ?: 1;
	if (args.src_len * repeat > args.dst_len)
		return -ENOSPC;

	buf = memdup_user(u64_to_user_ptr(args.src), args.src_len);
	if (IS_ERR(buf))
		return PTR_ERR(buf);
	if (args.flags & LKD_ECHO_UPPER)
		for (n = 0; n < args.src_len; n++)
			buf[n] = toupper(buf[n]);

	dst = u64_to_user_ptr(args.dst);
	ret = args.src_len * repeat;
	for (i = 0; i < repeat; i++) {
		if (copy_to_user(dst + i * args.src_len, buf, args.src_len)) {
			ret = -EFAULT;
			break;
		}
	}
	kfree(buf);
	return ret;
}
