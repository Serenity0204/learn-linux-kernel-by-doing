// SPDX-License-Identifier: GPL-2.0
/* Runs one part and checks its result. You do not need to change this file. */
#include <linux/errno.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "memhunt.h"

static int part;
module_param(part, int, 0444);

static bool run_label(void)
{
	char *s = label_dup("sensor-temperature-1");
	bool ok = s && !strcmp(s, "sensor-temperature-1");

	kfree(s);
	return ok;
}

static bool run_samples(void)
{
	static const u32 in[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
	u32 *samples = kmemdup(in, sizeof(in), GFP_KERNEL);
	bool ok;

	if (!samples)
		return false;
	/* 55, or something else if the loop reads one sample too many */
	ok = samples_sum(samples, ARRAY_SIZE(in)) == 55;
	kfree(samples);
	return ok;
}

static bool run_request(void)
{
	bool ok;

	ok = !req_submit(7) && !req_complete(1);
	/* a cancelled request: the device still answers, too late */
	ok = ok && !req_submit(8) && !req_cancel();
	ok = ok && req_complete(1) == -ENOENT;
	ok = ok && !req_submit(9) && !req_complete(1);
	return ok;
}

static bool run_xfer(void)
{
	/* too long: the setup fails after the buffer has been allocated */
	return xfer_run(64) == 0 && xfer_run(4096) == -EINVAL &&
	       xfer_run(64) == 0;
}

static bool run_limits(void)
{
	return limits_sum("10,20,30") == 60 &&
	       limits_sum("1,2,3,4,5") == 10;
}

static bool run_channel(void)
{
	u32 n = channel_first_error();

	if (n != 1)
		pr_info("memhunt: NOTE first error counted as %#x\n", n);
	return n == 1;
}

static bool (*const run[])(void) = {
	run_label, run_samples, run_request, run_xfer, run_limits, run_channel,
};

static int __init memhunt_init(void)
{
	if (part < 1 || part > ARRAY_SIZE(run))
		return -EINVAL;
	pr_info("memhunt: part %d %s\n", part,
		run[part - 1]() ? "PASS" : "FAIL");
	return 0;
}

static void __exit memhunt_exit(void)
{
	req_cancel();
}

module_init(memhunt_init);
module_exit(memhunt_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 17/1: six memory errors");
