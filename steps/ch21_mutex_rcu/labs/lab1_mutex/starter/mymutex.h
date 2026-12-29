/* SPDX-License-Identifier: GPL-2.0 */
/* The types of your mutex and table. The test code looks at these members. */
#ifndef MYMUTEX_H
#define MYMUTEX_H

#include <linux/atomic.h>
#include <linux/list.h>
#include <linux/rwsem.h>
#include <linux/sched.h>
#include <linux/spinlock.h>

struct lkd_mutex {
	atomic_long_t owner;		/* task_struct of the holder, 0: free */
	spinlock_t wait_lock;		/* protects waiters */
	struct list_head waiters;	/* of struct lkd_waiter, oldest first */
};

struct lkd_waiter {
	struct list_head entry;
	struct task_struct *task;
};

void lkd_mutex_init(struct lkd_mutex *m);
bool lkd_mutex_trylock(struct lkd_mutex *m);
void lkd_mutex_lock(struct lkd_mutex *m);
int lkd_mutex_lock_killable(struct lkd_mutex *m);	/* 0 or -EINTR */
int lkd_mutex_unlock(struct lkd_mutex *m);		/* 0 or -EPERM */

/*
 * Compare-and-swap on the lock word, provided by the test code. Use these two
 * instead of calling atomic_long_try_cmpxchg_*() yourself: the tests use them
 * to make other threads act at the worst possible moment.
 * Both return true if m->owner was @old and is now @new.
 */
bool lkd_cmpxchg_acquire(struct lkd_mutex *m, long old, long new);
bool lkd_cmpxchg_release(struct lkd_mutex *m, long old, long new);

/* A table of two numbers that must always be equal (step 5). */
struct cfg_table {
	struct rw_semaphore sem;
	int a;
	int b;
};

typedef void (*cfg_visit_t)(int a, int b, void *arg);
typedef void (*cfg_pause_t)(void *arg);

void table_init(struct cfg_table *t);
/* calls visit(a, b, arg) while the table is locked for reading */
void table_read(struct cfg_table *t, cfg_visit_t visit, void *arg);
/* sets a, calls pause(arg), sets b; nobody may see the state in between */
void table_update(struct cfg_table *t, int v, cfg_pause_t pause, void *arg);

#endif
