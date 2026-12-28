// SPDX-License-Identifier: GPL-2.0
/* The test harness. You do not need to change this file. */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/jiffies.h>
#include <linux/kthread.h>
#include <linux/ktime.h>
#include <linux/module.h>

#include "mylock.h"

#define ITERS		10000		/* per thread */
#define WAITERS		5
#define MAX_THREADS	8

static int steps = 5;
module_param(steps, int, 0444);

static struct tas_lock tas;
static struct ticket_lock ticket;
static struct mcs_lock mcs;

static void do_tas_lock(void)		{ tas_lock(&tas); }
static void do_tas_unlock(void)		{ tas_unlock(&tas); }
static void do_ticket_lock(void)	{ ticket_lock(&ticket); }
static void do_ticket_unlock(void)	{ ticket_unlock(&ticket); }
static void do_mcs_lock(void)		{ mcs_lock(&mcs); }
static void do_mcs_unlock(void)		{ mcs_unlock(&mcs); }

static void do_try_lock(void)
{
	while (!ticket_trylock(&ticket))
		cpu_relax();
}

struct lock_ops {
	const char *name;
	void (*lock)(void);
	void (*unlock)(void);
};

static const struct lock_ops tas_ops = { "tas", do_tas_lock, do_tas_unlock };
static const struct lock_ops ticket_ops = {
	"ticket", do_ticket_lock, do_ticket_unlock };
static const struct lock_ops mcs_ops = { "mcs", do_mcs_lock, do_mcs_unlock };
static const struct lock_ops try_ops = {
	"trylock", do_try_lock, do_ticket_unlock };

/* ---- a stuck lock must not hang the machine for ever ---- */

static struct hrtimer watchdog;
static const char *watchdog_what;

static enum hrtimer_restart watchdog_fn(struct hrtimer *t)
{
	panic("locktest: stuck for 30 s in %s: a CPU never got the lock",
	      watchdog_what);
	return HRTIMER_NORESTART;
}

static void watch(const char *what)
{
	watchdog_what = what;
	hrtimer_start(&watchdog, ms_to_ktime(30000), HRTIMER_MODE_REL);
}

/* ---- torture: everybody increments one plain counter ---- */

static const struct lock_ops *ops;
static unsigned long counter;		/* protected only by your lock */
static atomic_t inside, violations, ready, running;
static int nthreads;
static int last_cpu, streak, max_streak;
static DECLARE_COMPLETION(all_done);

static int torture_thread(void *unused)
{
	unsigned long v;
	int i, cpu;

	atomic_inc(&ready);
	while (atomic_read(&ready) < nthreads)
		cpu_relax();

	for (i = 0; i < ITERS; i++) {
		/*
		 * A lock holder that is preempted keeps everybody spinning,
		 * and a per-CPU MCS node must not be used by a second task.
		 */
		preempt_disable();
		ops->lock();

		if (atomic_inc_return(&inside) != 1)
			atomic_inc(&violations);
		cpu = smp_processor_id();
		streak = cpu == last_cpu ? streak + 1 : 1;
		last_cpu = cpu;
		max_streak = max(max_streak, streak);

		v = READ_ONCE(counter);
		udelay(1);		/* widen the window */
		WRITE_ONCE(counter, v + 1);
		atomic_dec(&inside);

		ops->unlock();
		preempt_enable();
		if (!(i % 256))
			cond_resched();
	}
	if (atomic_dec_and_test(&running))
		complete(&all_done);
	return 0;
}

static bool run_torture(int step, const struct lock_ops *o)
{
	struct task_struct *t[MAX_THREADS];
	unsigned long expected;
	int cpu, n = 0, i;
	u64 t0, ms;
	bool ok;

	ops = o;
	counter = 0;
	last_cpu = -1;
	max_streak = 0;
	atomic_set(&inside, 0);
	atomic_set(&violations, 0);
	atomic_set(&ready, 0);
	reinit_completion(&all_done);

	for_each_online_cpu(cpu) {
		if (n == MAX_THREADS)
			break;
		t[n] = kthread_create(torture_thread, NULL, "torture/%d", cpu);
		if (IS_ERR(t[n]))
			break;
		kthread_bind(t[n], cpu);
		n++;
	}
	nthreads = n;
	atomic_set(&running, n);
	watch(o->name);
	t0 = ktime_get_ns();
	for (i = 0; i < n; i++)
		wake_up_process(t[i]);
	if (n)
		wait_for_completion(&all_done);
	ms = div_u64(ktime_get_ns() - t0, NSEC_PER_MSEC);
	hrtimer_cancel(&watchdog);

	expected = (unsigned long)n * ITERS;
	ok = n >= 2 && counter == expected && !atomic_read(&violations);
	if (ok)
		pr_info("RESULT %d PASS %s: %lu of %lu\n",
			step, o->name, counter, expected);
	else
		pr_info("RESULT %d FAIL %s: counter %lu, expected %lu, two CPUs inside %d times\n",
			step, o->name, counter, expected,
			atomic_read(&violations));
	pr_info("TABLE %-8s %7d %8lu %8lu %6llu %8d\n", o->name, n,
		counter, expected, ms, max_streak);
	return ok;
}

/* ---- ticket lock: are the waiters served in the order they came? ---- */

static int order[WAITERS];
static atomic_t served, finished;

static int fifo_waiter(void *arg)
{
	ticket_lock(&ticket);
	order[atomic_inc_return(&served) - 1] = (long)arg;
	ticket_unlock(&ticket);
	atomic_inc(&finished);
	return 0;
}

/* Wait (without spinning) until *v reaches want. */
static bool wait_for_value(atomic_t *v, int want)
{
	unsigned long end = jiffies + 5 * HZ;

	while (atomic_read(v) != want) {
		if (time_after(jiffies, end))
			return false;
		usleep_range(500, 1000);
	}
	return true;
}

static bool fifo_round(void)
{
	int i, started = 0, early;
	bool ok = true;

	memset(&ticket, 0, sizeof(ticket));
	atomic_set(&served, 0);
	atomic_set(&finished, 0);

	ticket_lock(&ticket);		/* we hold it: ticket 0 */
	for (i = 0; i < WAITERS; i++) {
		struct task_struct *t;

		t = kthread_run(fifo_waiter, (void *)(long)i, "fifo/%d", i);
		if (IS_ERR(t)) {
			ok = false;
			break;
		}
		started++;
		/* the next one starts only when this one has its ticket */
		if (!wait_for_value(&ticket.next, i + 2)) {
			pr_info("RESULT 2 FAIL waiter %d took no ticket: next is %d, expected %d\n",
				i, atomic_read(&ticket.next), i + 2);
			ok = false;
			break;
		}
	}
	msleep(20);
	early = atomic_read(&served);
	ticket_unlock(&ticket);

	if (!wait_for_value(&finished, started)) {
		/* the waiters are still inside this module */
		panic("locktest: a ticket lock waiter never got the lock");
	}
	if (ok && early) {
		pr_info("RESULT 2 FAIL %d waiters got the lock while it was held\n",
			early);
		ok = false;
	}
	for (i = 0; ok && i < WAITERS; i++) {
		if (order[i] != i) {
			pr_info("RESULT 2 FAIL served in the order %d %d %d %d %d, expected 0 1 2 3 4\n",
				order[0], order[1], order[2], order[3],
				order[4]);
			ok = false;
		}
	}
	return ok;
}

static bool fifo_test(void)
{
	int round;

	watch("the FIFO test");
	for (round = 0; round < 3; round++) {
		if (!fifo_round())
			break;
	}
	hrtimer_cancel(&watchdog);
	if (round < 3)
		return false;
	pr_info("RESULT 2 PASS FIFO: 3 rounds, %d waiters served in order\n",
		WAITERS);
	return true;
}

/* ---- trylock ---- */

static bool trylock_test(void)
{
	bool a, b, c;
	int queued;

	memset(&ticket, 0, sizeof(ticket));
	watch("the trylock test");
	a = ticket_trylock(&ticket);		/* free: must succeed */
	b = ticket_trylock(&ticket);		/* taken: must fail */
	queued = atomic_read(&ticket.next) - atomic_read(&ticket.owner);
	if (a)
		ticket_unlock(&ticket);
	c = ticket_trylock(&ticket);		/* free again */
	if (c)
		ticket_unlock(&ticket);
	hrtimer_cancel(&watchdog);

	if (!a || b || !c) {
		pr_info("RESULT 4 FAIL trylock on free, taken, free gave %d %d %d, expected 1 0 1\n",
			a, b, c);
		return false;
	}
	if (queued != 1) {
		pr_info("RESULT 4 FAIL a failed trylock left %d tickets out, expected 1\n",
			queued);
		return false;
	}
	return true;
}

static int __init locktest_init(void)
{
	hrtimer_setup(&watchdog, watchdog_fn, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL);
	pr_info("TABLE %-8s %7s %8s %8s %6s %8s\n", "lock", "threads",
		"counter", "expected", "ms", "streak");

	if (steps >= 1)
		run_torture(1, &tas_ops);
	/* a lock that already failed the order test is not tortured */
	if (steps >= 2 && fifo_test()) {
		memset(&ticket, 0, sizeof(ticket));
		run_torture(2, &ticket_ops);
	}
	if (steps >= 3)
		run_torture(3, &mcs_ops);
	if (steps >= 4 && trylock_test()) {
		memset(&ticket, 0, sizeof(ticket));
		run_torture(4, &try_ops);
	}
	return 0;
}

static void __exit locktest_exit(void)
{
}

module_init(locktest_init);
module_exit(locktest_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("torture test for home-made spinlocks");
