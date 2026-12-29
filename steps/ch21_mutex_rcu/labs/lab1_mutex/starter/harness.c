// SPDX-License-Identifier: GPL-2.0
/* Tests mymutex.c and table.c. You do not need to change this file. */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>

#include "mymutex.h"

static int steps = 5;
module_param(steps, int, 0444);

#define THREADS	4
#define ROUNDS	100

static bool ok;		/* of the current step */
static struct lkd_mutex mx;

#define EXPECT(cond, fmt, ...)						\
	do {								\
		if (!(cond)) {						\
			pr_info("mutextest: NOTE " fmt "\n", ##__VA_ARGS__); \
			ok = false;					\
		}							\
	} while (0)

static long me(struct task_struct *t)
{
	return (long)t;
}

/* ---- the hook: make the holder unlock at the worst moment ---- */

enum hook_mode { HOOK_OFF, HOOK_BEFORE_SLEEP, HOOK_BEFORE_GIVING_UP };

static enum hook_mode hook_mode;
static struct task_struct *hook_victim;
static DECLARE_COMPLETION(hook_unlock);	/* tells the holder to unlock */
static bool holder_unlocked;

static void hook_fire(struct lkd_mutex *m, long holder)
{
	bool atomic = preempt_count() || irqs_disabled();
	int i;

	WRITE_ONCE(hook_mode, HOOK_OFF);
	complete(&hook_unlock);
	/*
	 * Busy wait: sleeping here would change the task state that the code
	 * under test has set. If it holds its wait_lock, the unlocker cannot
	 * finish; then it is enough that the lock word has changed.
	 */
	for (i = 0; i < 100000; i++) {
		if (atomic ? atomic_long_read(&m->owner) != holder :
		    READ_ONCE(holder_unlocked))
			break;
		udelay(10);
	}
}

bool lkd_cmpxchg_acquire(struct lkd_mutex *m, long old, long new)
{
	long seen = old;
	bool done = atomic_long_try_cmpxchg_acquire(&m->owner, &seen, new);
	enum hook_mode mode = READ_ONCE(hook_mode);

	if (!done && mode != HOOK_OFF && m == &mx && current == hook_victim &&
	    !list_empty(&m->waiters)) {
		if (mode == HOOK_BEFORE_SLEEP ||
		    (signal_pending(current) && !list_is_singular(&m->waiters)))
			hook_fire(m, seen);
	}
	return done;
}

bool lkd_cmpxchg_release(struct lkd_mutex *m, long old, long new)
{
	return atomic_long_try_cmpxchg_release(&m->owner, &old, new);
}

/* ---- helper threads ---- */

struct job {
	struct task_struct *task;
	struct completion entered, got, release, done;
	bool killable;
	bool hold;		/* keep the lock until told to release it */
	int ret;
	int unlock_ret;
	long owner_seen;	/* the lock word right after lock() */
};

static int lock_job(void *arg)
{
	struct job *j = arg;

	if (j->killable)
		allow_signal(SIGKILL);
	complete(&j->entered);
	if (j->killable)
		j->ret = lkd_mutex_lock_killable(&mx);
	else
		lkd_mutex_lock(&mx);
	j->owner_seen = atomic_long_read(&mx.owner);
	complete(&j->got);
	if (!j->ret) {
		if (j->hold)
			wait_for_completion(&j->release);
		j->unlock_ret = lkd_mutex_unlock(&mx);
	}
	complete(&j->done);
	return 0;
}

static int holder_job(void *arg)
{
	struct job *j = arg;

	lkd_mutex_lock(&mx);
	j->owner_seen = atomic_long_read(&mx.owner);
	complete(&j->got);
	wait_for_completion(&hook_unlock);
	j->unlock_ret = lkd_mutex_unlock(&mx);
	WRITE_ONCE(holder_unlocked, true);
	complete(&j->done);
	return 0;
}

static struct task_struct *start(int (*fn)(void *), void *arg, const char *name)
{
	struct task_struct *t = kthread_create(fn, arg, "%s", name);

	if (IS_ERR(t))
		panic("mutextest: cannot create a thread");
	get_task_struct(t);
	wake_up_process(t);
	return t;
}

static void start_job(struct job *j, int (*fn)(void *), const char *name)
{
	init_completion(&j->entered);
	init_completion(&j->got);
	init_completion(&j->release);
	init_completion(&j->done);
	j->task = start(fn, j, name);
}

static bool within(struct completion *c, unsigned int ms)
{
	return wait_for_completion_timeout(c, msecs_to_jiffies(ms));
}

/*
 * A thread that should have finished is still waiting. A correct wait loop
 * survives extra wake-ups, so wake it until it gets out.
 */
static void finish_job(struct job *j, const char *what)
{
	int i;

	complete(&j->release);
	if (!within(&j->done, 2000)) {
		EXPECT(0, "%s: the thread sleeps forever (lost wake-up?)", what);
		for (i = 0; !within(&j->done, 10); i++) {
			if (i > 300)
				panic("mutextest: stuck: %s\n", what);
			wake_up_process(j->task);
		}
	}
	kthread_stop_put(j->task);
}

/* Is it really asleep, and left alone while the lock stays taken? */
static bool sleeps_quietly(struct job *j)
{
	unsigned long switches;
	int i;

	for (i = 0; i < 100 && task_is_running(j->task); i++)
		msleep(20);
	if (task_is_running(j->task))
		return false;
	switches = READ_ONCE(j->task->nvcsw);
	msleep(100);
	return !task_is_running(j->task) && READ_ONCE(j->task->nvcsw) == switches;
}

/* ---- step 1 ---- */

static void test_fast_path(void)
{
	lkd_mutex_init(&mx);
	EXPECT(lkd_mutex_trylock(&mx), "trylock of a free mutex returns false");
	EXPECT(atomic_long_read(&mx.owner) == me(current),
	       "after trylock, owner is not the current task");
	EXPECT(!lkd_mutex_trylock(&mx), "trylock of a held mutex returns true");
	lkd_mutex_unlock(&mx);
	EXPECT(!atomic_long_read(&mx.owner), "after unlock, owner is not 0");
	lkd_mutex_lock(&mx);
	EXPECT(atomic_long_read(&mx.owner) == me(current),
	       "after lock of a free mutex, owner is not the current task");
	lkd_mutex_unlock(&mx);
	EXPECT(!atomic_long_read(&mx.owner), "after unlock, owner is not 0");
}

/* ---- step 2 ---- */

static int counter;
static atomic_t running;
static DECLARE_COMPLETION(all_done);

static int count_job(void *unused)
{
	int i, v;

	for (i = 0; i < ROUNDS; i++) {
		lkd_mutex_lock(&mx);
		v = counter;
		usleep_range(20, 40);	/* sleeping under a mutex is fine */
		counter = v + 1;
		lkd_mutex_unlock(&mx);
		cond_resched();
	}
	if (atomic_dec_and_test(&running))
		complete(&all_done);
	return 0;
}

static void test_contention(void)
{
	struct task_struct *t[THREADS];
	int i, round;

	lkd_mutex_init(&mx);
	counter = 0;
	reinit_completion(&all_done);
	atomic_set(&running, THREADS);
	for (i = 0; i < THREADS; i++)
		t[i] = start(count_job, NULL, "count");
	for (round = 0; !within(&all_done, 1000); round++) {
		if (round == 20)
			EXPECT(0, "threads sleep forever (lost wake-up?)");
		if (round > 40)
			panic("mutextest: stuck: counting\n");
		if (round >= 20)
			for (i = 0; i < THREADS; i++)
				wake_up_process(t[i]);
	}
	for (i = 0; i < THREADS; i++)
		kthread_stop_put(t[i]);
	EXPECT(counter == THREADS * ROUNDS, "counter is %d, expected %d",
	       counter, THREADS * ROUNDS);
}

static void test_sleeping(void)
{
	struct job w = {};

	lkd_mutex_init(&mx);
	lkd_mutex_lock(&mx);
	start_job(&w, lock_job, "waiter");
	within(&w.entered, 2000);
	msleep(20);
	EXPECT(!completion_done(&w.got), "lock() returned while another task holds the mutex");
	if (!completion_done(&w.got))
		EXPECT(sleeps_quietly(&w),
		       "the waiter does not sleep quietly (it spins or keeps waking up)");
	lkd_mutex_unlock(&mx);
	EXPECT(within(&w.got, 2000), "the waiter was not woken by unlock");
	finish_job(&w, "waiter after unlock");
}

/* The holder unlocks right before the waiter goes to sleep. */
static void test_no_lost_wakeup(void)
{
	struct job h = {}, w = {};

	lkd_mutex_init(&mx);
	reinit_completion(&hook_unlock);
	holder_unlocked = false;
	start_job(&h, holder_job, "holder");
	EXPECT(within(&h.got, 2000) && h.owner_seen == me(h.task),
	       "the holder does not own the mutex after lock()");

	init_completion(&w.entered);
	init_completion(&w.got);
	init_completion(&w.release);
	init_completion(&w.done);
	w.task = kthread_create(lock_job, &w, "waiter");
	if (IS_ERR(w.task))
		panic("mutextest: cannot create a thread");
	get_task_struct(w.task);
	hook_victim = w.task;
	WRITE_ONCE(hook_mode, HOOK_BEFORE_SLEEP);
	wake_up_process(w.task);

	msleep(100);
	if (READ_ONCE(hook_mode) != HOOK_OFF) {
		/* it never looked at the lock again after queueing */
		if (ok)
			EXPECT(0, "the waiter does not try the lock again after it queued itself");
		WRITE_ONCE(hook_mode, HOOK_OFF);
		complete(&hook_unlock);
	}
	EXPECT(within(&w.got, 2000),
	       "unlock happened just before the waiter slept, and it was lost");
	finish_job(&w, "waiter (unlock before sleep)");
	finish_job(&h, "holder");
}

/* ---- step 3 ---- */

struct intruder {
	int ret;
	struct completion done;
};

static int intruder_job(void *arg)
{
	struct intruder *in = arg;

	in->ret = lkd_mutex_unlock(&mx);
	complete(&in->done);
	return 0;
}

static int unlock_elsewhere(void)
{
	struct intruder in;
	struct task_struct *t;

	init_completion(&in.done);
	t = start(intruder_job, &in, "intruder");
	wait_for_completion(&in.done);
	kthread_stop_put(t);
	return in.ret;
}

static void test_owner_only(void)
{
	int ret;

	lkd_mutex_init(&mx);
	lkd_mutex_lock(&mx);
	ret = unlock_elsewhere();
	EXPECT(ret == -EPERM, "unlock by another task returned %d, expected -EPERM", ret);
	EXPECT(atomic_long_read(&mx.owner) == me(current),
	       "another task could take the mutex away from its holder");
	ret = lkd_mutex_unlock(&mx);
	EXPECT(ret == 0, "unlock by the holder returned %d, expected 0", ret);
	ret = lkd_mutex_unlock(&mx);
	EXPECT(ret == -EPERM, "unlock of a free mutex returned %d, expected -EPERM", ret);
}

/* ---- step 4 ---- */

static void test_killable(void)
{
	struct job w = { .killable = true };

	lkd_mutex_init(&mx);
	lkd_mutex_lock(&mx);
	start_job(&w, lock_job, "killable");
	within(&w.entered, 2000);
	msleep(20);
	EXPECT(!completion_done(&w.got), "lock_killable() returned while the mutex is held");
	if (!completion_done(&w.got))
		EXPECT(sleeps_quietly(&w), "the killable waiter does not sleep");
	send_sig(SIGKILL, w.task, 1);
	EXPECT(within(&w.got, 2000), "SIGKILL does not end the wait");
	if (completion_done(&w.got)) {
		EXPECT(w.ret == -EINTR, "lock_killable() returned %d, expected -EINTR", w.ret);
		EXPECT(list_empty(&mx.waiters), "the killed waiter is still in the list");
	}
	EXPECT(atomic_long_read(&mx.owner) == me(current),
	       "the holder lost the mutex when the waiter was killed");
	lkd_mutex_unlock(&mx);
	finish_job(&w, "killed waiter");
}

/* The wake-up goes to a waiter that is about to give up. */
static void test_wakeup_not_swallowed(void)
{
	struct job h = {}, w1 = { .killable = true }, w2 = {};

	lkd_mutex_init(&mx);
	reinit_completion(&hook_unlock);
	holder_unlocked = false;
	start_job(&h, holder_job, "holder");
	within(&h.got, 2000);
	start_job(&w1, lock_job, "first");
	within(&w1.entered, 2000);
	sleeps_quietly(&w1);
	start_job(&w2, lock_job, "second");
	within(&w2.entered, 2000);
	sleeps_quietly(&w2);

	hook_victim = w1.task;
	WRITE_ONCE(hook_mode, HOOK_BEFORE_GIVING_UP);
	send_sig(SIGKILL, w1.task, 1);
	msleep(100);
	if (READ_ONCE(hook_mode) != HOOK_OFF) {
		WRITE_ONCE(hook_mode, HOOK_OFF);
		complete(&hook_unlock);
	}
	EXPECT(within(&w2.got, 2000),
	       "the wake-up went to a waiter that gave up, and nobody else was told");
	finish_job(&w1, "first waiter");
	finish_job(&w2, "second waiter");
	finish_job(&h, "holder");
}

/* ---- step 5 ---- */

static struct cfg_table table;
static struct lkd_mutex plain;

struct actor {
	struct task_struct *task;
	struct completion inside, leave, done;
	int a, b;
};

static void stay_visit(int a, int b, void *arg)
{
	struct actor *x = arg;

	x->a = a;
	x->b = b;
	complete(&x->inside);
	wait_for_completion_timeout(&x->leave, 3 * HZ);
}

static void stay_pause(void *arg)
{
	struct actor *x = arg;

	complete(&x->inside);
	wait_for_completion_timeout(&x->leave, 3 * HZ);
}

static int reader_job(void *arg)
{
	struct actor *x = arg;

	table_read(&table, stay_visit, x);
	complete(&x->done);
	return 0;
}

static int writer_job(void *arg)
{
	struct actor *x = arg;

	table_update(&table, 7, stay_pause, x);
	complete(&x->done);
	return 0;
}

static void start_actor(struct actor *x, int (*fn)(void *), const char *name)
{
	init_completion(&x->inside);
	init_completion(&x->leave);
	init_completion(&x->done);
	x->task = start(fn, x, name);
}

static void end_actor(struct actor *x)
{
	complete(&x->leave);
	if (!within(&x->done, 10000))
		panic("mutextest: stuck: a user of the table\n");
	kthread_stop_put(x->task);
}

static void test_readers_together(void)
{
	struct actor r1, r2;

	table_init(&table);
	start_actor(&r1, reader_job, "reader1");
	within(&r1.inside, 2000);
	start_actor(&r2, reader_job, "reader2");
	EXPECT(within(&r2.inside, 500), "a second reader has to wait for the first one");
	complete(&r2.leave);
	end_actor(&r1);
	end_actor(&r2);
}

static void test_writer(void)
{
	struct actor r1, r2, w;
	bool w_in;

	table_init(&table);
	start_actor(&r1, reader_job, "reader1");
	within(&r1.inside, 2000);
	start_actor(&w, writer_job, "writer");
	w_in = within(&w.inside, 200);
	EXPECT(!w_in, "a writer got in while a reader is inside");
	start_actor(&r2, reader_job, "reader2");
	EXPECT(!within(&r2.inside, 200),
	       "a new reader overtook a waiting writer (the writer can starve)");
	complete(&r1.leave);
	if (!w_in)
		EXPECT(within(&w.inside, 2000), "the writer does not get in after the reader left");
	msleep(200);
	/* r2 must still be waiting, or have seen a consistent table */
	EXPECT(!completion_done(&r2.inside) || r2.a == r2.b,
	       "a reader saw a half-done update: a=%d b=%d", r2.a, r2.b);
	end_actor(&w);
	complete(&r2.leave);
	EXPECT(within(&r2.inside, 2000), "the second reader never got in");
	end_actor(&r1);
	end_actor(&r2);
}

/* not graded: how long do four readers take? */
static int timed_rounds;
static bool timed_rwsem;

static void nap(int a, int b, void *arg)
{
	usleep_range(2000, 2200);
}

static int timed_job(void *unused)
{
	int i;

	for (i = 0; i < timed_rounds; i++) {
		if (timed_rwsem) {
			table_read(&table, nap, NULL);
		} else {
			lkd_mutex_lock(&plain);
			nap(0, 0, NULL);
			lkd_mutex_unlock(&plain);
		}
	}
	if (atomic_dec_and_test(&running))
		complete(&all_done);
	return 0;
}

static s64 timed(bool rw)
{
	struct task_struct *t[THREADS];
	ktime_t t0 = ktime_get();
	int i;

	timed_rwsem = rw;
	timed_rounds = 25;
	reinit_completion(&all_done);
	atomic_set(&running, THREADS);
	for (i = 0; i < THREADS; i++)
		t[i] = start(timed_job, NULL, "timed");
	if (!within(&all_done, 60000))
		panic("mutextest: stuck: timing\n");
	for (i = 0; i < THREADS; i++)
		kthread_stop_put(t[i]);
	return ktime_ms_delta(ktime_get(), t0);
}

static void timing(const char *name, bool rw)
{
	s64 ms = timed(rw);

	pr_info("mutextest: TABLE 4 readers x 25 naps of 2 ms: %s %lld ms\n",
		name, ms);
}

/* ---- */

static void report(int step, const char *name)
{
	pr_info("mutextest: RESULT %d %s %s\n", step, ok ? "PASS" : "FAIL", name);
}

#define RUN(step, fn)			\
	do {				\
		ok = true;		\
		fn();			\
		report(step, #fn);	\
	} while (0)

static int __init harness_init(void)
{
	if (steps >= 1)
		RUN(1, test_fast_path);
	if (steps >= 2) {
		RUN(2, test_contention);
		RUN(2, test_sleeping);
		RUN(2, test_no_lost_wakeup);
	}
	if (steps >= 3)
		RUN(3, test_owner_only);
	if (steps >= 4) {
		RUN(4, test_killable);
		RUN(4, test_wakeup_not_swallowed);
	}
	if (steps >= 5) {
		RUN(5, test_readers_together);
		RUN(5, test_writer);
		lkd_mutex_init(&plain);
		table_init(&table);
		timing("mutex", false);
		timing("rwsem", true);
	}
	return 0;
}

static void __exit harness_exit(void)
{
}

module_init(harness_init);
module_exit(harness_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("tests for a sleeping mutex written by the reader");
