// SPDX-License-Identifier: GPL-2.0
/* Given: looks inside your three indexes. Do not change. */
#include <linux/rbtree_augmented.h>
#include <linux/slab.h>

#include "roster.h"

#define MAX_CHECK	2048

/* Every record on the list sits in the right bucket, and nothing else does. */
static bool check_hash(struct roster *r, struct seq_file *m, int live)
{
	struct person *p, *q;
	int bkt, total = 0;

	hash_for_each(r->by_name, bkt, q, hnode) {
		if (++total > live)
			break;
	}
	if (total != live) {
		seq_printf(m, "hash table: %d entries, expected %d\n", total, live);
		return false;
	}
	list_for_each_entry(p, &r->list, node) {
		bool found = false;

		bkt = hash_min(name_hash(p->name), ROSTER_BITS);
		hlist_for_each_entry(q, &r->by_name[bkt], hnode)
			found |= q == p;
		if (!found) {
			seq_printf(m, "hash table: %s is not in bucket %d\n", p->name, bkt);
			return false;
		}
	}
	return true;
}

/* roster_find() must work from the hash table alone: hide the other indexes. */
static bool check_find(struct roster *r, struct seq_file *m)
{
	struct person **all, *p;
	struct rb_root tree = r->by_score;
	bool ok = true;
	LIST_HEAD(hidden);
	int i, n = 0;

	all = kmalloc_array(MAX_CHECK, sizeof(*all), GFP_KERNEL);
	if (!all)
		return false;
	list_for_each_entry(p, &r->list, node)
		if (n < MAX_CHECK)
			all[n++] = p;

	list_splice_init(&r->list, &hidden);
	r->by_score = RB_ROOT;
	for (i = 0; i < n && ok; i++) {
		if (roster_find(r, all[i]->name) != all[i]) {
			seq_printf(m, "roster_find(%s) needs more than the hash table\n",
				   all[i]->name);
			ok = false;
		}
	}
	list_splice(&hidden, &r->list);
	r->by_score = tree;
	kfree(all);
	return ok;
}

static int black_height(struct rb_node *node)
{
	int n = 0;

	for (; node; node = rb_parent(node))
		n += rb_is_black(node);
	return n;
}

/* The tree holds every record, in order, and is a valid red-black tree. */
static bool check_tree(struct roster *r, struct seq_file *m, int live)
{
	struct person *p, *prev = NULL;
	struct rb_node *n;
	int count = 0, height = -1;

	for (n = rb_first(&r->by_score); n; n = rb_next(n)) {
		p = rb_entry(n, struct person, rb);
		if (++count > live)
			break;
		if (prev && (prev->score > p->score ||
			     (prev->score == p->score && strcmp(prev->name, p->name) >= 0))) {
			seq_printf(m, "tree: %s is before %s\n", prev->name, p->name);
			return false;
		}
		prev = p;
		if (rb_is_red(n) && (!rb_parent(n) || rb_is_red(rb_parent(n)))) {
			seq_puts(m, "tree: two red nodes in a row, or a red root (not rebalanced?)\n");
			return false;
		}
		if (n->rb_left && n->rb_right)
			continue;
		if (height >= 0 && height != black_height(n)) {
			seq_puts(m, "tree: unequal black height (not rebalanced?)\n");
			return false;
		}
		height = black_height(n);
	}
	if (count != live) {
		seq_printf(m, "tree: %d nodes, expected %d\n", count, live);
		return false;
	}
	return true;
}

void roster_check(struct roster *r, struct seq_file *m, int level, int live)
{
	struct person *p;
	int count = 0;

	list_for_each_entry(p, &r->list, node) {
		if (++count > live)
			break;
	}
	if (count != live) {
		seq_printf(m, "list: %d records, expected %d\n", count, live);
		return;
	}
	if (level >= 2 && (!check_hash(r, m, live) || !check_find(r, m)))
		return;
	if (level >= 3 && !check_tree(r, m, live))
		return;
	seq_printf(m, "ok %d\n", live);
}
