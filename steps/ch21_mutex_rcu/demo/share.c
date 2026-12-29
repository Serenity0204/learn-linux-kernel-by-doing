// SPDX-License-Identifier: GPL-2.0
/*
 * Two things to watch:
 *  1. synchronize_rcu() returns only after a reader that started earlier is done,
 *     while a reader that starts later already sees the new object.
 *  2. Four readers that each hold a lock for a while: one after another with a
 *     mutex, side by side with a rw_semaphore.
 */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/rcupdate.h>
#include <linux/rwsem.h>
#include <linux/slab.h>

#define READERS	4
#define ROUNDS	20

struct cfg {
	int version;
};

static struct cfg __rcu *cur;
static DECLARE_COMPLETION(inside);
static DECLARE_COMPLETION(left);

static int slow_reader(void *unused)
{
	struct cfg *c;

	rcu_read_lock();
	c = rcu_dereference(cur);
	complete(&inside);
	mdelay(200);		/* busy: we must not sleep in here */
	pr_info("share: old reader still sees version %d\n", c->version);
	rcu_read_unlock();
	complete(&left);
	return 0;
}

static int rcu_part(void)
{
	struct cfg *old, *new;
	struct task_struct *t;
	ktime_t t0;

	old = kmalloc(sizeof(*old), GFP_KERNEL);
	new = kmalloc(sizeof(*new), GFP_KERNEL);
	if (!old || !new)
		goto fail;
	old->version = 1;
	new->version = 2;
	rcu_assign_pointer(cur, old);

	t = kthread_create(slow_reader, NULL, "share_reader");
	if (IS_ERR(t))
		goto fail;
	get_task_struct(t);	/* so that we can wait for it to be gone */
	wake_up_process(t);
	wait_for_completion(&inside);

	rcu_assign_pointer(cur, new);
	rcu_read_lock();
	pr_info("share: new reader sees version %d\n", rcu_dereference(cur)->version);
	rcu_read_unlock();

	t0 = ktime_get();
	synchronize_rcu();
	pr_info("share: synchronize_rcu() took %lld ms\n",
		ktime_ms_delta(ktime_get(), t0));
	kfree(old);

	wait_for_completion(&left);
	kthread_stop_put(t);
	RCU_INIT_POINTER(cur, NULL);
	synchronize_rcu();
	kfree(new);
	return 0;
fail:
	RCU_INIT_POINTER(cur, NULL);
	kfree(old);
	kfree(new);
	return -ENOMEM;
}

static DEFINE_MUTEX(one);
static DECLARE_RWSEM(many);
static bool use_rwsem;
static atomic_t running;
static DECLARE_COMPLETION(all_done);

static int table_reader(void *unused)
{
	int i;

	for (i = 0; i < ROUNDS; i++) {
		if (use_rwsem)
			down_read(&many);
		else
			mutex_lock(&one);
		usleep_range(5000, 5500);	/* "read the table" */
		if (use_rwsem)
			up_read(&many);
		else
			mutex_unlock(&one);
	}
	if (atomic_dec_and_test(&running))
		complete(&all_done);
	return 0;
}

static void lock_part(const char *name, bool rw)
{
	struct task_struct *t[READERS] = {};
	ktime_t t0 = ktime_get();
	int i;

	use_rwsem = rw;
	reinit_completion(&all_done);
	atomic_set(&running, READERS);
	for (i = 0; i < READERS; i++) {
		t[i] = kthread_create(table_reader, NULL, "share_%d", i);
		if (IS_ERR(t[i])) {
			t[i] = NULL;
			if (atomic_dec_and_test(&running))
				complete(&all_done);
			continue;
		}
		get_task_struct(t[i]);
		wake_up_process(t[i]);
	}
	wait_for_completion(&all_done);
	for (i = 0; i < READERS; i++)
		if (t[i])
			kthread_stop_put(t[i]);
	pr_info("share: %d readers x %d rounds with %s: %lld ms\n", READERS,
		ROUNDS, name, ktime_ms_delta(ktime_get(), t0));
}

static int __init share_init(void)
{
	int ret = rcu_part();

	if (ret)
		return ret;
	lock_part("mutex", false);
	lock_part("rwsem", true);
	return 0;
}

static void __exit share_exit(void)
{
}

module_init(share_init);
module_exit(share_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("RCU grace period and mutex against rwsem");
