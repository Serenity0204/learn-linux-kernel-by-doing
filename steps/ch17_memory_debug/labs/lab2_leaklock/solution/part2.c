// SPDX-License-Identifier: GPL-2.0
/* A message log that lives as long as the module. */
#include <linux/list.h>
#include <linux/slab.h>

#include "lab.h"

struct entry {
	struct list_head node;
	char *text;
};

static LIST_HEAD(log_entries);

static noinline int log_add(int nr)
{
	struct entry *e = kzalloc(sizeof(*e), GFP_KERNEL);

	if (!e)
		return -ENOMEM;
	e->text = kasprintf(GFP_KERNEL, "event %d", nr);
	if (!e->text) {
		kfree(e);
		return -ENOMEM;
	}
	list_add_tail(&e->node, &log_entries);
	return 0;
}

int part2_run(void)
{
	int i;

	for (i = 0; i < 30; i++)
		if (log_add(i))
			return -ENOMEM;
	return list_count_nodes(&log_entries) == 30 ? 0 : -EIO;
}

void part2_exit(void)
{
	struct entry *e, *tmp;

	list_for_each_entry_safe(e, tmp, &log_entries, node) {
		list_del(&e->node);
		kfree(e->text);
		kfree(e);
	}
}
