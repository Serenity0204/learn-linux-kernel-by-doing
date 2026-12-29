// SPDX-License-Identifier: GPL-2.0
/*
 * Allocates and frees the routes, keeps count, and stages the meetings between
 * a reader and an updater that the tests need. You do not change this file.
 */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/sched/task.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "keeper.h"

#define ALIVE	0x600df00d
#define DEAD	0xdeadbeef

static atomic_t live, dead_reads, unlocked_reads;

struct route *route_new(int key, int hop)
{
	struct route *r = kzalloc(sizeof(*r), GFP_KERNEL);

	if (!r)
		return NULL;
	r->magic = ALIVE;
	r->key = key;
	r->hop = hop;
	INIT_LIST_HEAD(&r->node);
	atomic_inc(&live);
	return r;
}
EXPORT_SYMBOL_GPL(route_new);

void route_free(struct route *r)
{
	if (!r)
		return;
	WRITE_ONCE(r->magic, DEAD);
	atomic_dec(&live);
	kfree(r);
}
EXPORT_SYMBOL_GPL(route_free);

/* ---- the duel ---- */

static struct task_struct *stopping;	/* the reader that has to stop */
static bool updated;
static bool updated_while_stopped;
static DECLARE_COMPLETION(reader_stopped);

int route_hop(const struct route *r)
{
	int i;

	if (!rcu_preempt_depth())
		atomic_inc(&unlocked_reads);
	if (current == READ_ONCE(stopping)) {
		WRITE_ONCE(stopping, NULL);
		complete(&reader_stopped);
		/* a busy wait, because a reader must not sleep */
		for (i = 0; i < 1000 && !READ_ONCE(updated); i++)
			mdelay(1);
		updated_while_stopped = i < 1000;
	}
	if (READ_ONCE(r->magic) != ALIVE)
		atomic_inc(&dead_reads);
	return READ_ONCE(r->hop);
}
EXPORT_SYMBOL_GPL(route_hop);

struct side {
	struct duel *d;
	struct completion done;
};

static int reader_side(void *arg)
{
	struct side *s = arg;

	s->d->value = s->d->read(s->d->arg);
	complete(&s->done);
	return 0;
}

static int updater_side(void *arg)
{
	struct side *s = arg;

	s->d->update(s->d->arg);
	WRITE_ONCE(updated, true);
	complete(&s->done);
	return 0;
}

static struct task_struct *start(int (*fn)(void *), struct side *s,
				 const char *name)
{
	struct task_struct *t = kthread_create(fn, s, "%s", name);

	if (IS_ERR(t))
		panic("keeper: cannot create a thread");
	get_task_struct(t);
	return t;
}

static void join(struct task_struct *t, struct completion *done,
		 const char *what)
{
	if (!wait_for_completion_timeout(done, 15 * HZ))
		panic("keeper: stuck: the %s never returned\n", what);
	kthread_stop_put(t);
}

void keeper_duel(struct duel *d)
{
	struct side rs = { .d = d }, us = { .d = d };
	struct task_struct *reader, *updater;

	init_completion(&rs.done);
	init_completion(&us.done);
	reinit_completion(&reader_stopped);
	updated = false;
	updated_while_stopped = false;

	reader = start(reader_side, &rs, "duel_reader");
	WRITE_ONCE(stopping, reader);
	wake_up_process(reader);
	d->stopped = wait_for_completion_timeout(&reader_stopped, HZ);

	updater = start(updater_side, &us, "duel_updater");
	wake_up_process(updater);
	if (d->meanwhile) {
		msleep(200);
		d->meanwhile(d->arg);
	}
	join(reader, &rs.done, "reader");
	/* did the update finish while the reader was still standing there? */
	d->update_first = updated_while_stopped;
	join(updater, &us.done, "updater");
	WRITE_ONCE(stopping, NULL);
}
EXPORT_SYMBOL_GPL(keeper_duel);

int keeper_live(void)
{
	return atomic_read(&live);
}
EXPORT_SYMBOL_GPL(keeper_live);

void keeper_faults_reset(void)
{
	atomic_set(&dead_reads, 0);
	atomic_set(&unlocked_reads, 0);
}
EXPORT_SYMBOL_GPL(keeper_faults_reset);

int keeper_dead_reads(void)
{
	return atomic_read(&dead_reads);
}
EXPORT_SYMBOL_GPL(keeper_dead_reads);

int keeper_unlocked_reads(void)
{
	return atomic_read(&unlocked_reads);
}
EXPORT_SYMBOL_GPL(keeper_unlocked_reads);

/* ---- a slow reader, and what happens when routetab is unloaded ---- */

static struct task_struct *holder;
static DECLARE_COMPLETION(holding);

static int hold(void *arg)
{
	unsigned int i, ms = (long)arg;

	rcu_read_lock();
	complete(&holding);
	for (i = 0; i < ms; i++)
		mdelay(1);
	rcu_read_unlock();
	return 0;
}

void keeper_hold_reader(unsigned int ms)
{
	struct task_struct *t;

	reinit_completion(&holding);
	t = kthread_create(hold, (void *)(long)ms, "keeper_hold");
	if (IS_ERR(t))
		return;
	get_task_struct(t);
	holder = t;
	wake_up_process(t);
	wait_for_completion(&holding);
}
EXPORT_SYMBOL_GPL(keeper_hold_reader);

/* Runs after the module's exit function, before its code is thrown away. */
static int going(struct notifier_block *nb, unsigned long state, void *data)
{
	struct module *mod = data;

	if (state != MODULE_STATE_GOING || strcmp(mod->name, "routetab"))
		return NOTIFY_DONE;
	pr_info("keeper: UNLOAD %d\n", atomic_read(&live));
	/*
	 * If callbacks are still queued, their code is about to disappear.
	 * Wait for them here, so that a wrong answer does not crash the VM.
	 */
	rcu_barrier();
	if (holder) {
		kthread_stop_put(holder);
		holder = NULL;
	}
	return NOTIFY_OK;
}

static struct notifier_block going_nb = { .notifier_call = going };

static int __init keeper_init(void)
{
	return register_module_notifier(&going_nb);
}

static void __exit keeper_exit(void)
{
	unregister_module_notifier(&going_nb);
}

module_init(keeper_init);
module_exit(keeper_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("objects and test machinery of the RCU lab");
