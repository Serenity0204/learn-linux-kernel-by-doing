// SPDX-License-Identifier: GPL-2.0
/* A sleeping mutex. Write it; harness.c tests it. */
#include <linux/sched/signal.h>

#include "mymutex.h"

void lkd_mutex_init(struct lkd_mutex *m)
{
	atomic_long_set(&m->owner, 0);
	spin_lock_init(&m->wait_lock);
	INIT_LIST_HEAD(&m->waiters);
}

bool lkd_mutex_trylock(struct lkd_mutex *m)
{
	/* TODO(1): take the lock if it is free; never wait */
	return false;
}

void lkd_mutex_lock(struct lkd_mutex *m)
{
	/* TODO(1): the fast path */
	/* TODO(2): otherwise queue up and sleep until the lock is yours */
}

int lkd_mutex_lock_killable(struct lkd_mutex *m)
{
	/* TODO(4): like lkd_mutex_lock(), but a fatal signal ends the wait */
	return 0;
}

int lkd_mutex_unlock(struct lkd_mutex *m)
{
	/* TODO(1): release the lock */
	/* TODO(2): wake a waiter */
	/* TODO(3): only the holder may do this, everybody else gets -EPERM */
	return 0;
}
