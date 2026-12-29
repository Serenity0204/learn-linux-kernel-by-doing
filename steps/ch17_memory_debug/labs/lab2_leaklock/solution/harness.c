// SPDX-License-Identifier: GPL-2.0
/* Runs one part. You do not need to change this file. */
#include <linux/delay.h>
#include <linux/module.h>

#include "lab.h"

static int part = 1;
module_param(part, int, 0444);
/* mode=1: parts 4 and 6 add a second thread; used after mode=0 is clean */
static int mode;
module_param(mode, int, 0444);

static atomic_t between_calls;

void between_locks(void)
{
	atomic_inc(&between_calls);
	if (mode)
		msleep(100);
}

static int __init leaklock_init(void)
{
	int ret;

	switch (part) {
	case 1:
		ret = part1_run();
		break;
	case 2:
		ret = part2_run();
		break;
	case 3:
		ret = part3_run();
		break;
	case 4:
		ret = part4_run(mode);
		if (!ret && atomic_read(&between_calls) < 2) {
			pr_info("leaklock: NOTE between_locks() is not called\n");
			ret = -EINVAL;
		}
		break;
	case 5:
		ret = part5_run();
		break;
	case 6:
		ret = part6_run(mode);
		break;
	default:
		return -EINVAL;
	}
	pr_info("leaklock: part %d %s\n", part, ret ? "FAIL" : "PASS");
	return 0;
}

static void __exit leaklock_exit(void)
{
	switch (part) {
	case 1:
		part1_exit();
		break;
	case 2:
		part2_exit();
		break;
	case 3:
		part3_exit();
		break;
	case 4:
		part4_exit();
		break;
	case 5:
		part5_exit();
		break;
	case 6:
		part6_exit();
		break;
	}
}

module_init(leaklock_init);
module_exit(leaklock_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 17/2: leaks and locking mistakes");
