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

int lkd_source_register(const struct lkd_source *src)
{
	int i, ret = -ENOSPC;

	mutex_lock(&table_lock);
	if (find_slot(src->name)) {
		ret = -EEXIST;
		goto out;
	}
	for (i = 0; i < LKD_MAX_SOURCES; i++) {
		if (!slots[i].src) {
			slots[i] = (struct lkd_slot){ .src = src };
			ret = 0;
			break;
		}
	}
out:
	mutex_unlock(&table_lock);
	return ret;
}
EXPORT_SYMBOL_NS_GPL(lkd_source_register, "LKD_STATS");

void lkd_source_unregister(const struct lkd_source *src)
{
	int i;

	mutex_lock(&table_lock);
	for (i = 0; i < LKD_MAX_SOURCES; i++)
		if (slots[i].src == src)
			slots[i].src = NULL;
	mutex_unlock(&table_lock);
}
EXPORT_SYMBOL_NS_GPL(lkd_source_unregister, "LKD_STATS");

int lkd_table_show(char *buf)
{
	int i, len = 0;

	mutex_lock(&table_lock);
	for (i = 0; i < LKD_MAX_SOURCES; i++)
		if (slots[i].src)
			len += sysfs_emit_at(buf, len, "%s count=%lu sum=%ld\n",
					     slots[i].src->name,
					     slots[i].count, slots[i].sum);
	mutex_unlock(&table_lock);
	if (!len)
		len = sysfs_emit(buf, "0 sources\n");
	return len;
}

int lkd_table_sample(const char *name)
{
	const struct lkd_source *src;
	struct lkd_slot *slot;
	int value;

	mutex_lock(&table_lock);
	slot = find_slot(name);
	if (!slot) {
		mutex_unlock(&table_lock);
		return -ENOENT;
	}
	src = slot->src;
	/* fails if the module of the source is being removed */
	if (!try_module_get(src->owner)) {
		mutex_unlock(&table_lock);
		return -ENODEV;
	}
	mutex_unlock(&table_lock);

	/* may sleep for a long time, so the lock is not held here */
	value = src->sample();

	mutex_lock(&table_lock);
	if (slot->src == src) {
		slot->count++;
		slot->sum += value;
	}
	mutex_unlock(&table_lock);

	module_put(src->owner);
	return 0;
}
