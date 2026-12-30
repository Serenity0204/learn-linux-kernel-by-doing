// SPDX-License-Identifier: GPL-2.0
/*
 * The crash of lab 26/2: which way the request goes, and every number, is
 * chosen at random at load time. Do not read this file before you are done.
 */
#include <linux/kdebug.h>
#include <linux/module.h>
#include <linux/notifier.h>
#include <linux/random.h>
#include <linux/sched/task_stack.h>
#include <asm/ptrace.h>

struct lkdx_queue {
	u64 head;
	u64 depth;
};

static struct lkdx_queue *lkdx_queue;	/* never set up: this is the bug */
static unsigned int route;
static u64 seed;
static u64 truth_sector;	/* only for the test, not in the report */

static noinline u64 lkdx_mix(u64 x)
{
	u64 y = READ_ONCE(seed) ^ (x * 0x9e3779b97f4a7c15ULL);

	return (u32)(y >> 16) | 0x80000000u;
}

/* makes the compiler keep a buffer on the stack */
static noinline void lkdx_keep(u64 *buf)
{
	barrier_data(buf);
}

/* runs before the request and leaves old return addresses deep in the stack */
static noinline u64 lkdx_prepare(int depth)
{
	u64 buf[3];

	buf[0] = lkdx_mix(depth);
	lkdx_keep(buf);
	if (depth)
		buf[0] += lkdx_prepare(depth - 1);
	return buf[0] + lkdx_mix(buf[0]);
}

static noinline u64 lkdx_submit(u64 sector, u64 len)
{
	u64 slot = lkdx_mix(len);

	lkdx_queue->depth = slot + sector;
	return slot;
}

static noinline u64 lkdx_cache(u64 sector, u64 len, u64 tag)
{
	u64 buf[5] __uninitialized;
	u64 r;

	WRITE_ONCE(truth_sector, sector);
	buf[0] = lkdx_mix(tag);
	lkdx_keep(buf);
	r = lkdx_submit(buf[0], len);
	return r + sector + tag;
}

static noinline u64 lkdx_direct(u64 sector, u64 len, u64 tag)
{
	u64 buf[3] __uninitialized;
	u64 a, b, r;

	WRITE_ONCE(truth_sector, sector);
	a = lkdx_mix(len);
	b = lkdx_mix(a);
	buf[1] = b;
	lkdx_keep(buf);
	r = lkdx_submit(a, b);
	return r + sector + len + tag + a + b;
}

static noinline u64 lkdx_read(u64 len, u64 tag)
{
	u64 buf[6] __uninitialized;
	u64 sector, r;

	buf[2] = len;
	lkdx_keep(buf);
	sector = lkdx_mix(tag ^ 1);
	if (route & 2)
		r = lkdx_cache(sector, len, tag);
	else
		r = lkdx_direct(sector, len, tag);
	return r + sector;
}

static noinline u64 lkdx_write(u64 len, u64 tag)
{
	u64 buf[4] __uninitialized;
	u64 sector, check, r;

	buf[3] = tag;
	lkdx_keep(buf);
	sector = lkdx_mix(tag ^ 2);
	check = lkdx_mix(len);
	if (route & 2)
		r = lkdx_cache(sector, check, len);
	else
		r = lkdx_direct(sector, check, len);
	return r + sector + check;
}

static noinline u64 lkdx_request(u64 req_id, u64 len)
{
	u64 tag = lkdx_mix(len);
	u64 r;

	if (route & 1)
		r = lkdx_write(len, tag);
	else
		r = lkdx_read(len, tag);
	return r + req_id + tag;
}

/* What a "bt" has to work from: the raw words from rsp up, and the module's symbols. */
static int lkdx_init(void);

static u64 (*const map_fns[])(u64, u64) = { lkdx_submit, lkdx_read, lkdx_write, lkdx_request };

static int lkdx_die(struct notifier_block *nb, unsigned long code, void *data)
{
	struct pt_regs *regs = ((struct die_args *)data)->regs;
	u64 *p = (u64 *)regs->sp;
	u64 *top = task_stack_page(current) + THREAD_SIZE;
	int i;

	pr_alert("lkdx truth: sector=%#llx\n", truth_sector);
	for (i = 0; i < ARRAY_SIZE(map_fns); i++)
		pr_alert("lkdx map: %px %pS\n", map_fns[i], map_fns[i]);
	pr_alert("lkdx map: %px %pS\n", lkdx_cache, lkdx_cache);
	pr_alert("lkdx map: %px %pS\n", lkdx_direct, lkdx_direct);
	pr_alert("lkdx map: %px %pS\n", lkdx_mix, lkdx_mix);
	pr_alert("lkdx map: %px %pS\n", lkdx_keep, lkdx_keep);
	pr_alert("lkdx map: %px %pS\n", lkdx_prepare, lkdx_prepare);
	pr_alert("lkdx map: %px %pS\n", lkdx_die, lkdx_die);
	pr_alert("lkdx map: %px %pS\n", lkdx_init, lkdx_init);
	for (; p + 1 < top; p += 2)
		pr_alert("lkdx stack: %px: %016llx %016llx\n", p, p[0], p[1]);
	return NOTIFY_DONE;
}

static struct notifier_block lkdx_nb = { .notifier_call = lkdx_die };

/* not __init: the symbol list below points at it */
static noinline int lkdx_init(void)
{
	u64 req_id, len, r;

	seed = get_random_u64();
	/* never "read, then direct": that way is the worked example of chapter 26 */
	route = 1 + get_random_u32_below(3);
	req_id = get_random_u32() | 0x80000000u;
	len = lkdx_mix(req_id);
	register_die_notifier(&lkdx_nb);
	pr_info("lkdx truth: req_id=%#llx\n", req_id);

	r = lkdx_prepare(12);
	r += lkdx_request(req_id, len);
	pr_info("lkdx: %llu\n", r);
	return 0;
}

module_init(lkdx_init);

MODULE_DESCRIPTION("lab 26/2: recover an x86_64 call stack by hand");
MODULE_LICENSE("GPL");
