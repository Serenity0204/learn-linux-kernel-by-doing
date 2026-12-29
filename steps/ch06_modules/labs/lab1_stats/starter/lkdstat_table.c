// SPDX-License-Identifier: GPL-2.0
/* lkdstat: the table of sources, and the functions other modules may call. */
#include <linux/export.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/sysfs.h>

#include "lkdstat.h"

#define LKD_MAX_SOURCES 4

static struct lkd_slot {
	const struct lkd_source *src;	/* NULL: free */
	unsigned long count;
	long sum;
} slots[LKD_MAX_SOURCES];
static DEFINE_MUTEX(table_lock);

static struct lkd_slot *find_slot(const char *name)
{
	int i;

	for (i = 0; i < LKD_MAX_SOURCES; i++)
		if (slots[i].src && sysfs_streq(slots[i].src->name, name))
			return &slots[i];
	return NULL;
}

/*
 * TODO(3): write and export
 *   int lkd_source_register(const struct lkd_source *src);
 *	0, -EEXIST (the name is taken) or -ENOSPC (no free slot)
 *   void lkd_source_unregister(const struct lkd_source *src);
 *   int lkd_table_show(char *buf);	(not exported)
 *	one line per source: "<name> count=<n> sum=<s>", or "0 sources"
 * Protect slots[] with table_lock.
 */

/*
 * TODO(4): int lkd_table_sample(const char *name), not exported
 *	-ENOENT if there is no such source; otherwise call its sample()
 *	without holding table_lock, then add the result to count and sum.
 *
 * TODO(5): make sure the module of the source cannot be removed while
 *	sample() is running.
 */
