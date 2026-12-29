// SPDX-License-Identifier: GPL-2.0
/* lkduser: a source of numbers that plugs into lkdstat. */
#include <linux/completion.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/moduleparam.h>

#include "lkdstat.h"

/* TODO(1): parameters "name" (a string) and "values" (an array of int) */
static char *name = "clock";
static int values[8] = { 1, 2, 3 };
static int nvalues = 3;

/* TODO(1): parameter "scale"; TODO(2): accept only 1..100 for it */
static unsigned int scale = 1;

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
	/* TODO(3): register the source with lkdstat */
	return 0;
}

static void __exit lkduser_exit(void)
{
	/* TODO(3): and unregister it */
}

module_init(lkduser_init);
module_exit(lkduser_exit);

/* TODO(3): lkdstat exports its functions in a namespace: import it */
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 06/1: a source for lkdstat");
