// SPDX-License-Identifier: GPL-2.0
/* A table of clients. */
#include <linux/list.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "lab.h"

#define NAME_MAX_LEN 8

struct client {
	struct list_head node;
	u32 id;
	char name[NAME_MAX_LEN + 1];
};

static LIST_HEAD(clients);

static noinline int client_add(u32 id, const char *name)
{
	struct client *c = kzalloc(sizeof(*c), GFP_KERNEL);

	if (!c)
		return -ENOMEM;
	c->id = id;
	if (strlen(name) > NAME_MAX_LEN) {
		kfree(c);
		return -EINVAL;
	}
	strscpy(c->name, name, sizeof(c->name));
	list_add_tail(&c->node, &clients);
	return 0;
}

int part1_run(void)
{
	int i;

	for (i = 0; i < 4; i++)
		if (client_add(i, "sensor"))
			return -EIO;
	/* requests that must be refused */
	for (i = 0; i < 20; i++)
		if (client_add(100 + i, "a-name-that-is-too-long") != -EINVAL)
			return -EIO;
	return list_count_nodes(&clients) == 4 ? 0 : -EIO;
}

void part1_exit(void)
{
	struct client *c, *tmp;

	list_for_each_entry_safe(c, tmp, &clients, node) {
		list_del(&c->node);
		kfree(c);
	}
}
