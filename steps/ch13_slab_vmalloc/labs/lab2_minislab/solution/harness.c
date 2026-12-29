// SPDX-License-Identifier: GPL-2.0
/*
 * Tests slab.c. Write a step number to /sys/kernel/debug/minislab/run, then
 * read /sys/kernel/debug/minislab/result: "ok ..." or what went wrong.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt
#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/kthread.h>
#include <linux/mm.h>
#include <linux/random.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "minislab.h"

atomic_long_t ms_lock_count;
static atomic_long_t pages;

unsigned long ms_get_page(void)
{
	unsigned long addr = __get_free_page(GFP_ATOMIC);

	if (addr)
		atomic_long_inc(&pages);
	return addr;
}

void ms_put_page(unsigned long addr)
{
	atomic_long_dec(&pages);
	free_page(addr);
}

static char result[256];
static struct debugfs_blob_wrapper result_blob = { .data = result };
static bool failed;

#define FAIL(fmt, ...)							\
	do {								\
		if (!failed)						\
			snprintf(result, sizeof(result), fmt "\n",	\
				 ##__VA_ARGS__);			\
		failed = true;						\
	} while (0)

#define SIZE	64
#define LIVE	0x1badc0ffee0ddf00UL

/* the first word belongs to the free list, the second one is ours */
static void *get(struct ms_cache *c)
{
	unsigned long *obj = ms_alloc(c);

	if (!obj) {
		FAIL("ms_alloc() returned NULL");
		return NULL;
	}
	if (!IS_ALIGNED((unsigned long)obj, 8))
		FAIL("object %px is not aligned to 8 bytes", obj);
	else if (obj[1] == LIVE)
		FAIL("object %px was handed out twice", obj);
	obj[1] = LIVE;
	for (int i = 2; i < SIZE / 8; i++)
		obj[i] = (unsigned long)obj;
	return obj;
}

static void put(struct ms_cache *c, void *p)
{
	unsigned long *obj = p;

	if (!obj)
		return;
	for (int i = 2; i < SIZE / 8; i++)
		if (obj[i] != (unsigned long)obj) {
			FAIL("object %px was overwritten while in use", obj);
			break;
		}
	obj[1] = 0;
	ms_free(c, obj);
}

static void step3(struct ms_cache *c)
{
	void *obj[10], *a, *b;

	for (int i = 0; i < 10; i++) {
		obj[i] = get(c);
		if (!obj[i])
			return;
	}
	if (atomic_long_read(&pages) != 1)
		FAIL("10 objects of 64 bytes: expected 1 page, got %ld",
		     atomic_long_read(&pages));
	a = obj[3];
	b = obj[7];
	migrate_disable();
	put(c, b);
	put(c, a);
	if (*(void **)a != b)
		FAIL("freed %px, then %px: the first 8 bytes of the second should point to the first",
		     b, a);
	obj[3] = get(c);
	if (obj[3] != a)
		FAIL("the object freed last should come out first");
	obj[7] = get(c);
	migrate_enable();
	for (int i = 0; i < 10; i++)
		put(c, obj[i]);
}

#define MANY	1000

static void step4(struct ms_cache *c)
{
	void **obj = kcalloc(MANY, sizeof(*obj), GFP_KERNEL);
	long peak, now;

	if (!obj)
		return;
	/* one CPU throughout: its free objects are part of the count */
	migrate_disable();
	for (int i = 0; i < MANY && !failed; i++)
		obj[i] = get(c);
	peak = atomic_long_read(&pages);
	if (peak < 16 || peak > 18)
		FAIL("%d objects of 64 bytes: expected 16 to 18 pages, got %ld",
		     MANY, peak);
	for (int i = 0; i < MANY; i += 2)
		put(c, obj[i]);
	for (int i = 0; i < MANY && !failed; i += 2)
		obj[i] = get(c);
	now = atomic_long_read(&pages);
	if (now > peak + 1)
		FAIL("free every second object and allocate again: pages grew from %ld to %ld, partial slabs are not reused",
		     peak, now);
	for (int i = 0; i < MANY; i++)
		put(c, obj[i]);
	migrate_enable();
	now = atomic_long_read(&pages);
	if (now > 5)
		FAIL("all objects freed, but %ld pages are kept: give empty slabs back",
		     now);
	ms_shrink(c);
	now = atomic_long_read(&pages);
	if (now)
		FAIL("after ms_shrink() of an unused cache: %ld pages left", now);
	for (int i = 0; i < 3; i++)
		obj[i] = get(c);
	/* leak them on purpose: ms_destroy() has to notice */
	for (int i = 0; i < 3; i++)
		if (obj[i])
			((unsigned long *)obj[i])[1] = 0;
	kfree(obj);
}

#define THREADS	4
#define SLOTS	64
#define LOOPS	5000

static void *slot[SLOTS];
static atomic_t running;

/* Objects move between threads, so they are freed on other CPUs too. */
static int churn(void *data)
{
	struct ms_cache *c = data;

	for (int i = 0; i < LOOPS && !failed; i++) {
		void *obj = get(c);

		put(c, xchg(&slot[get_random_u32_below(SLOTS)], obj));
		if (!(i % 256))
			cond_resched();
	}
	atomic_dec(&running);
	return 0;
}

static void stress(struct ms_cache *c)
{
	atomic_set(&running, THREADS);
	for (int i = 0; i < THREADS; i++) {
		struct task_struct *t = kthread_run(churn, c, "ms_churn/%d", i);

		if (IS_ERR(t)) {
			atomic_dec(&running);
			FAIL("cannot start a thread");
		}
	}
	while (atomic_read(&running))
		msleep(20);
	for (int i = 0; i < SLOTS; i++)
		put(c, xchg(&slot[i], NULL));
}

static void step5(struct ms_cache *c)
{
	atomic_long_set(&ms_lock_count, 0);
	stress(c);
	if (!atomic_long_read(&ms_lock_count))
		FAIL("the threads never took the lock with ms_lock()");
}

#define ROUNDS	1000
#define HELD	100

static void step6(struct ms_cache *c)
{
	void *obj[HELD];
	long locks;

	atomic_long_set(&ms_lock_count, 0);
	migrate_disable();
	for (int r = 0; r < ROUNDS && !failed; r++) {
		for (int i = 0; i < HELD; i++)
			obj[i] = get(c);
		for (int i = 0; i < HELD; i++)
			put(c, obj[i]);
	}
	migrate_enable();
	locks = atomic_long_read(&ms_lock_count);
	if (locks > ROUNDS * HELD / 4)
		FAIL("%d allocations and frees took the lock %ld times: most should not need it",
		     2 * ROUNDS * HELD, locks);
	stress(c);
	if (!failed)
		snprintf(result, sizeof(result),
			 "ok %d allocations and %d frees, lock taken %ld times\n",
			 ROUNDS * HELD, ROUNDS * HELD, locks);
}

static void run_step(int step)
{
	static void (* const fn[])(struct ms_cache *) = {
		step3, step4, step5, step6,
	};
	struct ms_cache *c;
	unsigned int leaked, expected;

	failed = false;
	result[0] = '\0';
	c = ms_create(SIZE);
	if (!c) {
		FAIL("ms_create(64) returned NULL");
		goto out;
	}
	fn[step - 3](c);
	expected = step == 4 ? 3 : 0;
	leaked = ms_destroy(c);
	/* after a failure the counts mean nothing */
	if (!failed && leaked != expected)
		FAIL("ms_destroy(): expected %u objects still allocated, got %u",
		     expected, leaked);
	if (!failed && atomic_long_read(&pages))
		FAIL("ms_destroy() left %ld pages behind",
		     atomic_long_read(&pages));
	if (!result[0])
		strscpy(result, "ok\n");
out:
	atomic_long_set(&pages, 0);
	result_blob.size = strlen(result);
}

static DEFINE_MUTEX(run_mutex);

static ssize_t run_write(struct file *file, const char __user *ubuf,
			 size_t len, loff_t *ppos)
{
	int step, ret;

	ret = kstrtoint_from_user(ubuf, len, 0, &step);
	if (ret)
		return ret;
	if (step < 3 || step > 6)
		return -EINVAL;
	mutex_lock(&run_mutex);
	run_step(step);
	mutex_unlock(&run_mutex);
	return len;
}

static const struct file_operations run_fops = {
	.owner = THIS_MODULE,
	.write = run_write,
};

static struct dentry *dir;

static int __init harness_init(void)
{
	dir = debugfs_create_dir("minislab", NULL);
	debugfs_create_file("run", 0200, dir, NULL, &run_fops);
	debugfs_create_blob("result", 0400, dir, &result_blob);
	return 0;
}

static void __exit harness_exit(void)
{
	debugfs_remove(dir);
}

module_init(harness_init);
module_exit(harness_exit);
MODULE_DESCRIPTION("Chapter 13 lab: a mini slab allocator");
MODULE_LICENSE("GPL");
