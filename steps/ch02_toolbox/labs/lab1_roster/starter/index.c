// SPDX-License-Identifier: GPL-2.0
/*
 * Your code. main.c holds a mutex around every call, so no locking here.
 * The steps are described in README.md; TODO(n) belongs to step n.
 */
#include <linux/errno.h>

#include "roster.h"

void roster_init(struct roster *r)
{
	INIT_LIST_HEAD(&r->list);
	hash_init(r->by_name);
	r->by_score = RB_ROOT;
}

/* Frees every record. Called when the module is unloaded. */
void roster_destroy(struct roster *r)
{
	/* TODO(1): walk the list, unlink and person_free() every record */
}

/* Returns 0, -EEXIST for a name that is already there, or -ENOMEM. */
int roster_add(struct roster *r, const char *name, unsigned int score)
{
	/*
	 * TODO(1): person_alloc(), append to the list
	 * TODO(2): refuse a duplicate name, add to the hash table
	 * TODO(3): insert into the tree
	 */
	return -EOPNOTSUPP;
}

/* The record of this name, or NULL. Must use the hash table. */
struct person *roster_find(struct roster *r, const char *name)
{
	/* TODO(2) */
	return NULL;
}

/* Removes one record from every index and frees it. -ENOENT if unknown. */
int roster_del(struct roster *r, const char *name)
{
	/*
	 * TODO(2): list and hash table
	 * TODO(3): and the tree
	 */
	return -EOPNOTSUPP;
}

/* Removes every record with score < min_score, returns how many. */
int roster_purge(struct roster *r, unsigned int min_score)
{
	/* TODO(4) */
	return -EOPNOTSUPP;
}

/* "name score" per line, in insertion order. */
void roster_show_list(struct roster *r, struct seq_file *m)
{
	/* TODO(1): list_for_each() and container_of(), seq_printf() */
}

/* "name score" per line, lowest score first. */
void roster_show_rank(struct roster *r, struct seq_file *m)
{
	/* TODO(3): rb_first(), rb_next(), rb_entry() */
}
