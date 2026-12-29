// SPDX-License-Identifier: GPL-2.0
/* lkdstat: the module parameters of the statistics provider. */
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/sysfs.h>

#include "lkdstat.h"

/* reading /sys/module/lkdstat/parameters/report lists the sources */
static int report_get(char *buf, const struct kernel_param *kp)
{
	/* TODO(3): let lkdstat_table.c fill buf */
	return sysfs_emit(buf, "0 sources\n");
}

static const struct kernel_param_ops report_ops = {
	.get = report_get,
};
module_param_cb(report, &report_ops, NULL, 0444);

/* writing a name to .../parameters/sample asks that source for a number */
static int sample_set(const char *val, const struct kernel_param *kp)
{
	/* TODO(4): pass the name on to lkdstat_table.c */
	return -EOPNOTSUPP;
}

static const struct kernel_param_ops sample_ops = {
	.set = sample_set,
};
module_param_cb(sample, &sample_ops, NULL, 0200);

static int __init lkdstat_init(void)
{
	pr_info("lkdstat: ready\n");
	return 0;
}

static void __exit lkdstat_exit(void)
{
	pr_info("lkdstat: bye\n");
}

module_init(lkdstat_init);
module_exit(lkdstat_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 06/1: a table of number sources");
