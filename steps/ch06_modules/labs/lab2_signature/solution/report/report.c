// SPDX-License-Identifier: GPL-2.0
/* Uses lkdmath.ko to add up four numbers. */
#include <linux/init.h>
#include <linux/module.h>
#include <linux/printk.h>

#include "lkdmath.h"

static long data[8] = { 1, 2, 3, 4 };

static int __init report_init(void)
{
	pr_info("report: sum = %ld\n", lkd_sum(data, 4));
	return 0;
}

static void __exit report_exit(void)
{
}

module_init(report_init);
module_exit(report_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 06/2: a user of lkdmath");
