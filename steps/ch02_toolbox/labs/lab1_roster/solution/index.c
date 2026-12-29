// SPDX-License-Identifier: GPL-2.0
/* Reference solution. main.c holds a mutex around every call. */
#include <linux/container_of.h>
#include <linux/errno.h>

#include "roster.h"

void roster_init(struct roster *r)
{
	INIT_LIST_HEAD(&r->list);
	hash_init(r->by_name);
	r->by_score = RB_ROOT;
}

/* Unlink from all three indexes, then free. */
static void roster_drop(struct roster *r, struct person *p)
{
	list_del(&p->node);
	hash_del(&p->hnode);
	rb_erase(&p->rb, &r->by_score);
	person_free(p);
}

void roster_destroy(struct roster *r)
{
	struct person *p, *next;

	list_for_each_entry_safe(p, next, &r->list, node)
		roster_drop(r, p);
}

static void tree_insert(struct roster *r, struct person *new)
{
	struct rb_node **link = &r->by_score.rb_node, *parent = NULL;

	while (*link) {
		struct person *p = rb_entry(*link, struct person, rb);
		bool less;

		parent = *link;
		if (new->score != p->score)
			less = new->score < p->score;
		else
			less = strcmp(new->name, p->name) < 0;
		link = less ? &parent->rb_left : &parent->rb_right;
	}
	rb_link_node(&new->rb, parent, link);
	rb_insert_color(&new->rb, &r->by_score);
}

int roster_add(struct roster *r, const char *name, unsigned int score)
{
	struct person *p;

	if (roster_find(r, name))
		return -EEXIST;
	p = person_alloc(name, score);
	if (!p)
		return -ENOMEM;
	list_add_tail(&p->node, &r->list);
	hash_add(r->by_name, &p->hnode, name_hash(p->name));
	tree_insert(r, p);
	return 0;
}

struct person *roster_find(struct roster *r, const char *name)
{
	struct person *p;

	hash_for_each_possible(r->by_name, p, hnode, name_hash(name)) {
		/* other names share the bucket */
		if (!strcmp(p->name, name))
			return p;
	}
	return NULL;
}

int roster_del(struct roster *r, const char *name)
{
	struct person *p = roster_find(r, name);

	if (!p)
		return -ENOENT;
	roster_drop(r, p);
	return 0;
}

int roster_purge(struct roster *r, unsigned int min_score)
{
	struct person *p, *next;
	int n = 0;

	list_for_each_entry_safe(p, next, &r->list, node) {
		if (p->score < min_score) {
			roster_drop(r, p);
			n++;
		}
	}
	return n;
}

void roster_show_list(struct roster *r, struct seq_file *m)
{
	struct list_head *pos;

	list_for_each(pos, &r->list) {
		struct person *p = container_of(pos, struct person, node);

		seq_printf(m, "%s %u\n", p->name, p->score);
	}
}

void roster_show_rank(struct roster *r, struct seq_file *m)
{
	struct rb_node *n;

	for (n = rb_first(&r->by_score); n; n = rb_next(n)) {
		struct person *p = rb_entry(n, struct person, rb);

		seq_printf(m, "%s %u\n", p->name, p->score);
	}
}
