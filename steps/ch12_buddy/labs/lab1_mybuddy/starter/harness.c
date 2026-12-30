// SPDX-License-Identifier: GPL-2.0
/*
 * The given half of the lab. It takes one order-10 block from the kernel,
 * lets mybuddy.c manage it and checks the result with its own records:
 * which pages it was given and has not returned. From that alone the free
 * blocks of a correct buddy system follow.
 *
 * debugfs files in /sys/kernel/debug/buddylab:
 *   test   write a step number to run that check
 *   cmd    "reset ORDER", "alloc ORDER", "free OFFSET ORDER"
 *   state  what mb_show() prints
 */
#include <linux/atomic.h>
#include <linux/bitmap.h>
#include <linux/completion.h>
#include <linux/debugfs.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/prandom.h>
#include <linux/slab.h>

#include "mybuddy.h"

#define NR_THREADS	4
#define NR_OPS		20000
#define NR_HELD		64

struct held {
	struct page *page;
	unsigned int order;
};

static struct page *area;
static unsigned int top;		/* order of the managed area */
static atomic_t owner[MB_MAX_PAGES];	/* 0: the page is not handed out */
static atomic_t broken;
static DEFINE_MUTEX(harness_lock);
static struct dentry *dir;

#define FAIL(fmt, ...) ({					\
	if (!atomic_xchg(&broken, 1))				\
		pr_info("buddylab: " fmt "\n", ##__VA_ARGS__);	\
	-EINVAL; })

static void reset(unsigned int order)
{
	int i;

	top = order;
	for (i = 0; i < MB_MAX_PAGES; i++)
		atomic_set(&owner[i], 0);
	atomic_set(&broken, 0);
	mb_init(area, order);
}

/* Record that @id now owns the block, after checking that it may. */
static int claim(struct page *page, unsigned int order, int id)
{
	unsigned long off = page_to_pfn(page) - page_to_pfn(area);
	unsigned long i;

	if (off >= (1UL << top) || off + (1UL << order) > (1UL << top))
		return FAIL("alloc(%u) returned a block outside the area", order);
	if (off & ((1UL << order) - 1))
		return FAIL("alloc(%u) returned offset %lu, not aligned", order, off);
	for (i = off; i < off + (1UL << order); i++)
		if (atomic_cmpxchg(&owner[i], 0, id))
			return FAIL("alloc(%u) returned offset %lu: page %lu is already in use",
				    order, off, i);
	for (i = off; i < off + (1UL << order); i++)
		*(int *)page_address(area + i) = id;
	return 0;
}

static struct page *take(unsigned int order, int id)
{
	struct page *page = mb_alloc(order);

	if (page && claim(page, order, id))
		return NULL;
	return page;
}

static int give_back(struct page *page, unsigned int order, int id)
{
	unsigned long off = page_to_pfn(page) - page_to_pfn(area);
	unsigned long i;
	int ret;

	for (i = off; i < off + (1UL << order); i++) {
		if (*(int *)page_address(area + i) != id)
			return FAIL("page %lu was written by somebody else", i);
		atomic_set(&owner[i], 0);
	}
	ret = mb_free(page, order);
	if (ret)
		return FAIL("free(offset %lu, order %u) of an allocated block returned %d",
			    off, order, ret);
	return 0;
}

/* Cut the pages we do not hold into the largest aligned blocks. */
static void expected_blocks(unsigned long *map, unsigned int *count)
{
	DECLARE_BITMAP(covered, MB_MAX_PAGES);
	unsigned long off, i, n;
	int o;

	bitmap_zero(covered, MB_MAX_PAGES);
	for (o = top; o >= 0; o--) {
		n = 1UL << o;
		count[o] = 0;
		bitmap_zero(map + o * BITS_TO_LONGS(MB_MAX_PAGES), MB_MAX_PAGES);
		for (off = 0; off < (1UL << top); off += n) {
			if (test_bit(off, covered))
				continue;
			for (i = off; i < off + n; i++)
				if (atomic_read(&owner[i]))
					break;
			if (i < off + n)
				continue;
			bitmap_set(covered, off, n);
			__set_bit(off, map + o * BITS_TO_LONGS(MB_MAX_PAGES));
			count[o]++;
		}
	}
}

/* Do the free blocks of mybuddy.c agree with our records? */
static int check_state(const char *when)
{
	static unsigned long map[NR_PAGE_ORDERS * BITS_TO_LONGS(MB_MAX_PAGES)];
	static unsigned int offs[MB_MAX_PAGES];
	unsigned int count[NR_PAGE_ORDERS];
	unsigned long *bits;
	int o, i, n;

	expected_blocks(map, count);
	for (o = 0; o <= top; o++) {
		bits = map + o * BITS_TO_LONGS(MB_MAX_PAGES);
		n = mb_free_blocks(o, offs, MB_MAX_PAGES);
		if (n != count[o])
			return FAIL("%s: order %d has %d free blocks, expected %u",
				    when, o, n, count[o]);
		for (i = 0; i < n; i++)
			if (offs[i] >= (1U << top) || !__test_and_clear_bit(offs[i], bits))
				return FAIL("%s: offset %u is not a free block of order %d",
					    when, offs[i], o);
	}
	return 0;
}

static int step_init(void)
{
	reset(MB_MAX_ORDER);
	if (check_state("after mb_init"))
		return -EINVAL;
	reset(4);
	return check_state("after mb_init(order 4)");
}

static int step_alloc(void)
{
	static const unsigned int orders[] = { 0, 0, 3, 1, 9, 5, 0, 2, 7 };
	unsigned int count[NR_PAGE_ORDERS];
	static unsigned long map[NR_PAGE_ORDERS * BITS_TO_LONGS(MB_MAX_PAGES)];
	int i, o, left = 0;

	reset(MB_MAX_ORDER);
	for (i = 0; i < ARRAY_SIZE(orders); i++) {
		if (!take(orders[i], 1))
			return FAIL("alloc(%u) failed although memory is free", orders[i]);
		if (check_state("after alloc"))
			return -EINVAL;
	}
	/* every page that is left must be reachable with order 0 */
	expected_blocks(map, count);
	for (o = 0; o <= top; o++)
		left += count[o] << o;
	for (i = 0; take(0, 1); i++)
		;
	if (atomic_read(&broken))
		return -EINVAL;
	if (i != left)
		return FAIL("%d pages were free, alloc(0) succeeded %d times", left, i);
	return check_state("when everything is allocated");
}

static int step_free(void)
{
	static const unsigned int orders[] = { 0, 3, 0, 1, 6, 0, 2, 9, 0, 4, 1, 0 };
	static const unsigned int seq[] = { 3, 0, 7, 5, 2, 11, 4, 9, 1, 8, 10, 6 };
	struct page *p[ARRAY_SIZE(orders)];
	struct page *all;
	int i;

	reset(MB_MAX_ORDER);
	for (i = 0; i < ARRAY_SIZE(orders); i++) {
		p[i] = take(orders[i], 1);
		if (!p[i])
			return FAIL("alloc(%u) failed although memory is free", orders[i]);
	}
	for (i = 0; i < ARRAY_SIZE(seq); i++) {
		if (give_back(p[seq[i]], orders[seq[i]], 1))
			return -EINVAL;
		if (check_state("after free"))
			return -EINVAL;
	}
	all = take(MB_MAX_ORDER, 1);
	if (!all)
		return FAIL("all blocks are free but alloc(%d) failed", MB_MAX_ORDER);
	return give_back(all, MB_MAX_ORDER, 1);
}

static int refused(struct page *page, unsigned int order, const char *what)
{
	int ret = mb_free(page, order);

	if (ret != -EINVAL)
		return FAIL("%s: mb_free() returned %d, expected -EINVAL", what, ret);
	return check_state(what);
}

static int step_errors(void)
{
	struct page *a, *b, *all;

	reset(MB_MAX_ORDER);
	if (mb_alloc(MB_MAX_ORDER + 1))
		return FAIL("alloc(%d) did not fail", MB_MAX_ORDER + 1);
	all = take(MB_MAX_ORDER, 1);
	if (!all)
		return FAIL("alloc(%d) failed on a fresh area", MB_MAX_ORDER);
	if (mb_alloc(0) || mb_alloc(MB_MAX_ORDER))
		return FAIL("an empty allocator handed out a block");
	if (give_back(all, MB_MAX_ORDER, 1))
		return -EINVAL;

	a = take(2, 1);
	b = take(2, 1);
	if (!a || !b)
		return FAIL("alloc(2) failed although memory is free");
	if (refused(a, 1, "free with a smaller order") ||
	    refused(a, 3, "free with a larger order") ||
	    refused(a + 1, 0, "free of a page inside a block") ||
	    refused(a + 2, 1, "free of the upper half of a block") ||
	    refused(a + 1, 2, "free of a misaligned offset") ||
	    refused(area + MB_MAX_PAGES, 0, "free of a page behind the area") ||
	    refused(area - 1, 0, "free of a page before the area"))
		return -EINVAL;
	if (give_back(a, 2, 1))
		return -EINVAL;
	if (refused(a, 2, "double free") || refused(area + 512, 9, "free of a free block"))
		return -EINVAL;
	if (give_back(b, 2, 1))
		return -EINVAL;
	/* b has been merged away by now: still a double free */
	return refused(b, 2, "double free after a merge");
}

struct worker {
	struct completion done;
	int id;
	int nr;
	struct held held[NR_HELD];
};

static int stress_thread(void *data)
{
	struct worker *w = data;
	struct rnd_state rnd;
	int i, slot;

	prandom_seed_state(&rnd, 1000 + w->id);	/* a fixed seed */
	for (i = 0; i < NR_OPS && !atomic_read(&broken); i++) {
		if (w->nr < NR_HELD && (prandom_u32_state(&rnd) & 1)) {
			struct held *h = &w->held[w->nr];

			/* mostly small blocks */
			h->order = __ffs(prandom_u32_state(&rnd) | BIT(6));
			h->page = take(h->order, w->id);
			if (h->page)
				w->nr++;
		} else if (w->nr) {
			slot = prandom_u32_state(&rnd) % w->nr;
			give_back(w->held[slot].page, w->held[slot].order, w->id);
			w->held[slot] = w->held[--w->nr];
		}
		if (!(i % 64))
			cond_resched();
	}
	kthread_complete_and_exit(&w->done, 0);	/* never back into the module */
}

static int step_stress(void)
{
	struct worker *w;
	struct task_struct *t;
	struct page *all;
	int i, ret = -EINVAL;

	w = kcalloc(NR_THREADS, sizeof(*w), GFP_KERNEL);
	if (!w)
		return -ENOMEM;
	reset(MB_MAX_ORDER);
	for (i = 0; i < NR_THREADS; i++) {
		init_completion(&w[i].done);
		w[i].id = i + 1;
		t = kthread_run(stress_thread, &w[i], "buddylab/%d", i);
		if (IS_ERR(t))
			complete(&w[i].done);
	}
	for (i = 0; i < NR_THREADS; i++)
		wait_for_completion(&w[i].done);

	/* blocks are still held: the state must match them */
	if (atomic_read(&broken) || check_state("after the threads stopped"))
		goto out;
	for (i = 0; i < NR_THREADS; i++)
		while (w[i].nr) {
			struct held *h = &w[i].held[--w[i].nr];

			if (give_back(h->page, h->order, w[i].id))
				goto out;
		}
	if (check_state("after everything was freed"))
		goto out;
	all = take(MB_MAX_ORDER, 1);
	if (!all) {
		FAIL("alloc(%d) failed after everything was freed", MB_MAX_ORDER);
		goto out;
	}
	ret = give_back(all, MB_MAX_ORDER, 1);
	if (!ret)
		pr_info("buddylab: %d threads, %d operations each: no overlap, no lost page\n",
			NR_THREADS, NR_OPS);
out:
	kfree(w);
	return ret;
}

static int (*const steps[])(void) = {
	step_init, step_alloc, step_free, step_errors, step_stress,
};

static ssize_t test_write(struct file *file, const char __user *buf,
			  size_t len, loff_t *ppos)
{
	unsigned int n;
	int ret;

	ret = kstrtouint_from_user(buf, len, 0, &n);
	if (ret)
		return ret;
	if (n < 1 || n > ARRAY_SIZE(steps))
		return -EINVAL;
	mutex_lock(&harness_lock);
	ret = steps[n - 1]();
	mutex_unlock(&harness_lock);
	return ret ? ret : len;
}

static ssize_t cmd_write(struct file *file, const char __user *ubuf,
			 size_t len, loff_t *ppos)
{
	unsigned int a, b;
	struct page *page;
	char buf[32];
	int ret = 0;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';

	mutex_lock(&harness_lock);
	if (sscanf(buf, "reset %u", &a) == 1 && a <= MB_MAX_ORDER) {
		reset(a);
	} else if (sscanf(buf, "alloc %u", &a) == 1) {
		page = mb_alloc(a);
		if (page)
			pr_info("buddylab: alloc(%u) = offset %lu\n", a,
				page_to_pfn(page) - page_to_pfn(area));
		else
			ret = -ENOMEM;
	} else if (sscanf(buf, "free %u %u", &a, &b) == 2 && a < MB_MAX_PAGES) {
		ret = mb_free(area + a, b);
	} else {
		ret = -EINVAL;
	}
	mutex_unlock(&harness_lock);
	return ret ? ret : len;
}

static int state_show(struct seq_file *m, void *unused)
{
	mb_show(m);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(state);

static const struct file_operations test_fops = {
	.owner = THIS_MODULE,
	.write = test_write,
};

static const struct file_operations cmd_fops = {
	.owner = THIS_MODULE,
	.write = cmd_write,
};

static int __init buddylab_init(void)
{
	area = alloc_pages(GFP_KERNEL, MB_MAX_ORDER);
	if (!area)
		return -ENOMEM;
	reset(MB_MAX_ORDER);
	dir = debugfs_create_dir("buddylab", NULL);
	debugfs_create_file("test", 0200, dir, NULL, &test_fops);
	debugfs_create_file("cmd", 0200, dir, NULL, &cmd_fops);
	debugfs_create_file("state", 0444, dir, NULL, &state_fops);
	pr_info("buddylab: managing pfn 0x%lx..0x%lx\n", page_to_pfn(area),
		page_to_pfn(area) + MB_MAX_PAGES - 1);
	return 0;
}

static void __exit buddylab_exit(void)
{
	debugfs_remove(dir);
	__free_pages(area, MB_MAX_ORDER);
}

module_init(buddylab_init);
module_exit(buddylab_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 12/1: a buddy system of your own");
