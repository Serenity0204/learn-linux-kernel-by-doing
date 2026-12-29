/* SPDX-License-Identifier: GPL-2.0 */
/* The objects of this lab and what keeper.ko offers. Do not change. */
#ifndef KEEPER_H
#define KEEPER_H

#include <linux/list.h>
#include <linux/rculist.h>
#include <linux/rcupdate.h>
#include <linux/types.h>

struct route {
	unsigned int magic;		/* tells whether the object is alive */
	int key;
	int hop;
	struct list_head node;
	struct rcu_head rcu;
};

/* Allocates a route. GFP_KERNEL: may sleep. NULL on failure. */
struct route *route_new(int key, int hop);
/* The only way to free a route. Does not sleep. */
void route_free(struct route *r);
/*
 * Reads r->hop. Use it whenever a reader looks at a route: the tests let other
 * threads act while you are in here, and check that @r is still alive.
 */
int route_hop(const struct route *r);

/* ---- for the test code ---- */

struct duel {
	int (*read)(void *arg);		/* stops inside route_hop() ... */
	void (*update)(void *arg);	/* ... while this runs */
	void (*meanwhile)(void *arg);	/* optional: runs while both do */
	void *arg;
	/* results */
	int value;			/* what read() returned */
	bool stopped;			/* read() got as far as route_hop() */
	bool update_first;		/* update() returned while read() stood */
};

void keeper_duel(struct duel *d);
int keeper_live(void);			/* routes allocated and not yet freed */
void keeper_faults_reset(void);
int keeper_dead_reads(void);		/* route_hop() on a freed object */
int keeper_unlocked_reads(void);	/* route_hop() outside rcu_read_lock() */
void keeper_hold_reader(unsigned int ms);	/* a reader that stays ms */

#endif
