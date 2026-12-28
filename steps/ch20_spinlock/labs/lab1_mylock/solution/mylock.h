/* SPDX-License-Identifier: GPL-2.0 */
/* The lock types. The harness looks into them, so keep the members. */
#ifndef MYLOCK_H
#define MYLOCK_H

#include <linux/atomic.h>
#include <linux/types.h>

struct tas_lock {
	atomic_t locked;		/* 0: free, 1: taken */
};

struct ticket_lock {
	atomic_t next;			/* next ticket to hand out */
	atomic_t owner;			/* ticket that may enter now */
};

struct mcs_node {
	struct mcs_node *next;
	int locked;			/* set by the CPU in front of us */
};

struct mcs_lock {
	struct mcs_node *tail;		/* last in line, NULL: free */
};

/* All three start out free when filled with zeroes. */
void tas_lock(struct tas_lock *l);
void tas_unlock(struct tas_lock *l);

void ticket_lock(struct ticket_lock *l);
void ticket_unlock(struct ticket_lock *l);
bool ticket_trylock(struct ticket_lock *l);

void mcs_lock(struct mcs_lock *l);
void mcs_unlock(struct mcs_lock *l);

#endif
