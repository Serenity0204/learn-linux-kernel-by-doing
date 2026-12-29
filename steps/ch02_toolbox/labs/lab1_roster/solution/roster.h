/* SPDX-License-Identifier: GPL-2.0 */
/* Given. One set of records, three indexes on it. */
#ifndef ROSTER_H
#define ROSTER_H

#include <linux/hashtable.h>
#include <linux/jhash.h>
#include <linux/list.h>
#include <linux/rbtree.h>
#include <linux/seq_file.h>
#include <linux/string.h>

#define NAME_LEN	16
#define ROSTER_BITS	6	/* 64 buckets */

/* One record. It is linked into all three indexes through its own members. */
struct person {
	char name[NAME_LEN];
	unsigned int score;
	struct list_head node;		/* insertion order */
	struct hlist_node hnode;	/* by name */
	struct rb_node rb;		/* by score, then name */
};

struct roster {
	struct list_head list;
	DECLARE_HASHTABLE(by_name, ROSTER_BITS);
	struct rb_root by_score;
};

/* Use this as the hash key, the checker looks for the record in this bucket. */
static inline u32 name_hash(const char *name)
{
	return jhash(name, strlen(name), 0);
}

/* main.c: every record comes from here and goes back here. */
struct person *person_alloc(const char *name, unsigned int score);
void person_free(struct person *p);

/* index.c: your code. main.c calls these with a mutex held. */
void roster_init(struct roster *r);
void roster_destroy(struct roster *r);
int roster_add(struct roster *r, const char *name, unsigned int score);
struct person *roster_find(struct roster *r, const char *name);
int roster_del(struct roster *r, const char *name);
int roster_purge(struct roster *r, unsigned int min_score);
void roster_show_list(struct roster *r, struct seq_file *m);
void roster_show_rank(struct roster *r, struct seq_file *m);

/* check.c */
void roster_check(struct roster *r, struct seq_file *m, int level, int live);

#endif
