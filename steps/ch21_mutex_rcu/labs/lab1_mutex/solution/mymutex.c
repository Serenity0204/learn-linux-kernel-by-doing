// SPDX-License-Identifier: GPL-2.0
/* A sleeping mutex: a lock word, a list of sleepers, wake the oldest one. */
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
	return lkd_cmpxchg_acquire(m, 0, (long)current);
}

/* the caller holds wait_lock */
static void wake_first(struct lkd_mutex *m)
{
	struct lkd_waiter *first;

	first = list_first_entry_or_null(&m->waiters, struct lkd_waiter, entry);
	if (first)
		wake_up_process(first->task);
}

static int lock_slowpath(struct lkd_mutex *m, unsigned int state)
{
	struct lkd_waiter waiter = { .task = current };
	int ret = 0;

	/* queue up first: from now on an unlock will wake somebody */
	spin_lock(&m->wait_lock);
	list_add_tail(&waiter.entry, &m->waiters);
	spin_unlock(&m->wait_lock);

	for (;;) {
		/* state first, then look: a wake-up in between is not lost */
		set_current_state(state);
		if (lkd_mutex_trylock(m))
			break;
		if (signal_pending_state(state, current)) {
			ret = -EINTR;
			break;
		}
		schedule();
	}
	__set_current_state(TASK_RUNNING);

	spin_lock(&m->wait_lock);
	list_del(&waiter.entry);
	/* the wake-up may have been meant for us: pass it on */
	if (ret)
		wake_first(m);
	spin_unlock(&m->wait_lock);
	return ret;
}

void lkd_mutex_lock(struct lkd_mutex *m)
{
	might_sleep();
	if (!lkd_mutex_trylock(m))
		lock_slowpath(m, TASK_UNINTERRUPTIBLE);
}

int lkd_mutex_lock_killable(struct lkd_mutex *m)
{
	might_sleep();
	if (lkd_mutex_trylock(m))
		return 0;
	return lock_slowpath(m, TASK_KILLABLE);
}

int lkd_mutex_unlock(struct lkd_mutex *m)
{
	/* fails unless the current task is the owner */
	if (!lkd_cmpxchg_release(m, (long)current, 0))
		return -EPERM;

	spin_lock(&m->wait_lock);
	wake_first(m);
	spin_unlock(&m->wait_lock);
	return 0;
}
