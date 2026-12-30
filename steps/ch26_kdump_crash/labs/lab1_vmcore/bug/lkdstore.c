// SPDX-License-Identifier: GPL-2.0
/*
 * The planted bug of lab 26/1. Loading the module is enough to run into it.
 * Do not read this file before you have found the answers in the dump.
 */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/kthread.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/random.h>
#include <linux/slab.h>

#define NSESSIONS 4

struct lkd_session;

struct lkd_session_ops {
	void (*report)(struct lkd_session *s);
};

struct lkd_session {
	struct list_head node;
	u32 id;
	u32 hits;
	const struct lkd_session_ops *ops;
	char user[16];
};

static struct lkd_store {
	struct mutex lock;		/* protects sessions */
	struct list_head sessions;
	u32 first_id;
	u32 victim;
} store;

static struct kmem_cache *session_cache;
static struct task_struct *tasks[3];

static DECLARE_COMPLETION(audit_has_pointer);
static DECLARE_COMPLETION(session_gone);
static DECLARE_COMPLETION(audit_done);

static void session_report(struct lkd_session *s)
{
	pr_info("lkdstore: session %#x of %s, %u hits\n", s->id, s->user, s->hits);
}

static const struct lkd_session_ops session_ops = {
	.report = session_report,
};

static struct lkd_session *session_find(u32 id)
{
	struct lkd_session *s;

	list_for_each_entry(s, &store.sessions, node)
		if (s->id == id)
			return s;
	return NULL;
}

/* keep this thread in the dump, asleep, until rmmod */
static int park(void)
{
	while (!kthread_should_stop())
		msleep_interruptible(100);
	return 0;
}

static int lkd_nop(void *unused)
{
	return 0;
}

/* use up a random number of pids, so that every dump has its own */
static void shift_pids(void)
{
	struct task_struct *t;
	int n = get_random_u32_below(200);

	while (n--) {
		t = kthread_run(lkd_nop, NULL, "lkd_nop");
		if (!IS_ERR(t))
			kthread_stop(t);
	}
}

/* BUG 1: uses the session after it has dropped the lock, and holds no reference */
static noinline void lkd_audit_one(u32 id)
{
	struct lkd_session *s;

	mutex_lock(&store.lock);
	s = session_find(id);
	mutex_unlock(&store.lock);
	if (!s)
		return;

	complete(&audit_has_pointer);
	wait_for_completion(&session_gone);
	msleep(300);		/* "a slow audit" */

	s->ops->report(s);
	complete(&audit_done);
}

/* BUG 2: waits for another thread with the lock held */
static noinline void lkd_expire_one(u32 id)
{
	struct lkd_session *s;

	mutex_lock(&store.lock);
	s = session_find(id);
	if (s) {
		list_del(&s->node);
		kmem_cache_free(session_cache, s);
	}
	complete(&session_gone);
	wait_for_completion(&audit_done);
	mutex_unlock(&store.lock);
}

static int lkd_audit_fn(void *unused)
{
	lkd_audit_one(store.first_id + store.victim);
	return park();
}

static int lkd_expire_fn(void *unused)
{
	wait_for_completion(&audit_has_pointer);
	lkd_expire_one(store.first_id + store.victim);
	return park();
}

static int lkd_stats_fn(void *unused)
{
	struct lkd_session *s;
	u32 total = 0;

	msleep(100);
	mutex_lock(&store.lock);
	list_for_each_entry(s, &store.sessions, node)
		total += s->hits;
	mutex_unlock(&store.lock);
	pr_info("lkdstore: %u hits\n", total);
	return park();
}

static int (*const thread_fns[])(void *) = { lkd_audit_fn, lkd_expire_fn, lkd_stats_fn };

static int __init lkdstore_init(void)
{
	static const char * const users[NSESSIONS] = { "alice", "bob", "carol", "dave" };
	static const char * const names[] = { "lkd_audit", "lkd_expire", "lkd_stats" };
	struct lkd_session *s;
	int i;

	mutex_init(&store.lock);
	INIT_LIST_HEAD(&store.sessions);
	store.first_id = 0x1000 + get_random_u32_below(0x9000);
	store.victim = get_random_u32_below(NSESSIONS);

	/*
	 * Poison freed objects and remember who freed them: what booting with
	 * slub_debug=PU,lkd_session would do for this cache.
	 */
	session_cache = kmem_cache_create("lkd_session", sizeof(*s), 0,
					  SLAB_POISON | SLAB_STORE_USER, NULL);
	if (!session_cache)
		return -ENOMEM;

	for (i = 0; i < NSESSIONS; i++) {
		s = kmem_cache_zalloc(session_cache, GFP_KERNEL);
		if (!s)
			return -ENOMEM;	/* a lab module: the VM is thrown away */
		s->id = store.first_id + i;
		s->hits = 10 + i;
		s->ops = &session_ops;
		strscpy(s->user, users[i]);
		list_add_tail(&s->node, &store.sessions);
	}

	shift_pids();
	for (i = 0; i < ARRAY_SIZE(thread_fns); i++) {
		tasks[i] = kthread_run(thread_fns[i], NULL, "%s", names[i]);
		if (IS_ERR(tasks[i]))
			return PTR_ERR(tasks[i]);
	}
	return 0;
}

module_init(lkdstore_init);

MODULE_DESCRIPTION("lab 26/1: a use-after-free to be found in a vmcore");
MODULE_LICENSE("GPL");
