// SPDX-License-Identifier: GPL-2.0
/* lkduser: a source of numbers that plugs into lkdstat. */
#include <linux/completion.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>

#include "lkdstat.h"

static char *name = "clock";
module_param(name, charp, 0444);
MODULE_PARM_DESC(name, "name of this source");

static int values[8] = { 1, 2, 3 };
static int nvalues = 3;
module_param_array(values, int, &nvalues, 0444);
MODULE_PARM_DESC(values, "numbers to hand out, in turn");

static unsigned int scale = 1;

/* called at load time and on every write to .../parameters/scale */
static int scale_set(const char *val, const struct kernel_param *kp)
{
	return param_set_uint_minmax(val, kp, 1, 100);
}

static const struct kernel_param_ops scale_ops = {
	.set = scale_set,
	.get = param_get_uint,
};
module_param_cb(scale, &scale_ops, &scale, 0644);
MODULE_PARM_DESC(scale, "each number is multiplied by this (1..100)");

/* for the experiment of step 5: keep the caller inside our code */
static bool hold;
module_param(hold, bool, 0644);
static DECLARE_COMPLETION(released);

static int release_set(const char *val, const struct kernel_param *kp)
{
	complete(&released);
	return 0;
}

static const struct kernel_param_ops release_ops = {
	.set = release_set,
};
module_param_cb(release, &release_ops, NULL, 0200);

static int user_sample(void)
{
	static unsigned int next;

	if (hold && wait_for_completion_killable(&released))
		return 0;
	if (!nvalues)
		return 0;
	return values[next++ % nvalues] * scale;
}

static struct lkd_source source = {
	.sample = user_sample,
	.owner = THIS_MODULE,
};

static int __init lkduser_init(void)
{
	source.name = name;
	return lkd_source_register(&source);
}

static void __exit lkduser_exit(void)
{
	lkd_source_unregister(&source);
}

module_init(lkduser_init);
module_exit(lkduser_exit);

MODULE_IMPORT_NS("LKD_STATS");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 06/1: a source for lkdstat");
