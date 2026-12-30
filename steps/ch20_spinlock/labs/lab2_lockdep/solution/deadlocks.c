// SPDX-License-Identifier: GPL-2.0
/*
 * Four small pieces of a driver, each with one locking mistake.
 * Load one of them with: insmod deadlocks.ko scenario=N
 *
 * Keep the lockdep_assert_held() lines: they say which data a lock protects.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/completion.h>
#include <linux/interrupt.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/timer.h>

static int scenario;
module_param(scenario, int, 0444);

/* ---------- 1: statistics ---------- */

static DEFINE_SPINLOCK(stats_lock);
static int stats_ok, stats_bad;

static int stats_total_locked(void)
{
	lockdep_assert_held(&stats_lock);
	return stats_ok + stats_bad;
}

static int stats_total(void)
{
	int total;

	spin_lock(&stats_lock);
	total = stats_total_locked();
	spin_unlock(&stats_lock);
	return total;
}

/* Count one event and return how many there have been. */
static int stats_add(bool good)
{
	int total;

	spin_lock(&stats_lock);
	lockdep_assert_held(&stats_lock);
	if (good)
		stats_ok++;
	else
		stats_bad++;
	total = stats_total_locked();
	spin_unlock(&stats_lock);
	return total;
}

static bool run_stats(void)
{
	stats_add(true);
	stats_add(false);
	return stats_add(true) == 3 && stats_total() == 3;
}

/* ---------- 2: a pool of jobs ---------- */

static DEFINE_SPINLOCK(free_lock);	/* protects nr_free */
static DEFINE_SPINLOCK(busy_lock);	/* protects nr_busy */
static int nr_free = 8, nr_busy;

static void move_job(int from_free)
{
	lockdep_assert_held(&free_lock);
	lockdep_assert_held(&busy_lock);
	nr_free -= from_free;
	nr_busy += from_free;
}

static void job_submit(void)
{
	spin_lock(&free_lock);
	spin_lock(&busy_lock);
	move_job(1);
	spin_unlock(&busy_lock);
	spin_unlock(&free_lock);
}

/* the same order as job_submit(): free_lock first */
static void job_complete(void)
{
	spin_lock(&free_lock);
	spin_lock(&busy_lock);
	move_job(-1);
	spin_unlock(&busy_lock);
	spin_unlock(&free_lock);
}

static DECLARE_COMPLETION(thread_done);

static int job_thread(void *fn)
{
	((void (*)(void))fn)();
	/* not complete() + return: rmmod could free the code we return to */
	kthread_complete_and_exit(&thread_done, 0);
}

/* Run fn in its own thread and wait, so the two paths never overlap. */
static bool run_in_thread(void (*fn)(void), const char *name)
{
	if (IS_ERR(kthread_run(job_thread, (void *)fn, "%s", name)))
		return false;
	wait_for_completion(&thread_done);
	return true;
}

static bool run_jobs(void)
{
	return run_in_thread(job_submit, "submit") &&
	       run_in_thread(job_submit, "submit") &&
	       run_in_thread(job_complete, "complete") &&
	       nr_free == 7 && nr_busy == 1;
}

/* ---------- 3: a counter shared with a timer ---------- */

static DEFINE_SPINLOCK(rx_lock);
static int rx_packets;
static DECLARE_COMPLETION(timer_ran);

static void rx_count(void)
{
	lockdep_assert_held(&rx_lock);
	rx_packets++;
}

/* Runs in softirq context. */
static void rx_timer_fn(struct timer_list *t)
{
	spin_lock(&rx_lock);
	rx_count();
	spin_unlock(&rx_lock);
	complete(&timer_ran);
}

static DEFINE_TIMER(rx_timer, rx_timer_fn);

/* Runs in process context: keep the timer off this CPU while we hold it. */
static void rx_inject(void)
{
	spin_lock_bh(&rx_lock);
	rx_count();
	spin_unlock_bh(&rx_lock);
}

static bool run_timer(void)
{
	rx_inject();
	mod_timer(&rx_timer, jiffies + 1);
	wait_for_completion(&timer_ran);
	rx_inject();
	return rx_packets == 3;
}

/* ---------- 4: a list of names ---------- */

struct name {
	struct list_head node;
	char *text;
};

static DEFINE_SPINLOCK(names_lock);	/* protects names */
static LIST_HEAD(names);

static void names_insert(struct name *n)
{
	lockdep_assert_held(&names_lock);
	list_add_tail(&n->node, &names);
}

static int name_add(const char *text)
{
	struct name *n;

	/* everything that may sleep happens before the lock is taken */
	n = kmalloc(sizeof(*n), GFP_KERNEL);
	if (!n)
		return -ENOMEM;
	n->text = kstrdup(text, GFP_KERNEL);
	if (!n->text) {
		kfree(n);
		return -ENOMEM;
	}

	spin_lock(&names_lock);
	names_insert(n);
	spin_unlock(&names_lock);
	return 0;
}

static void names_free(void)
{
	struct name *n, *tmp;

	/* module init or exit: nobody else can see the list */
	list_for_each_entry_safe(n, tmp, &names, node) {
		list_del(&n->node);
		kfree(n->text);
		kfree(n);
	}
}

static bool run_names(void)
{
	struct name *n;
	int count = 0;

	if (name_add("eth0") || name_add("uart1"))
		return false;
	list_for_each_entry(n, &names, node)
		count++;
	return count == 2;
}

/* ---------- */

static int __init deadlocks_init(void)
{
	bool (*const run[])(void) = {
		run_stats, run_jobs, run_timer, run_names,
	};

	if (scenario < 1 || scenario > ARRAY_SIZE(run))
		return -EINVAL;
	pr_info("RESULT %d %s\n", scenario,
		run[scenario - 1]() ? "PASS" : "FAIL");
	return 0;
}

static void __exit deadlocks_exit(void)
{
	timer_shutdown_sync(&rx_timer);
	names_free();
}

module_init(deadlocks_init);
module_exit(deadlocks_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("locking mistakes for lockdep to find");
