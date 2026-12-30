// SPDX-License-Identifier: GPL-2.0
/*
 * The test module: insmod atomtest.ko step=N checks steps 1..N and prints
 * one "PASS n" or "FAIL n: why" line each.
 */
#define pr_fmt(fmt) "atomtest: " fmt
#include <linux/completion.h>
#include <linux/kallsyms.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/limits.h>
#include <asm/insn.h>

#include "my_atomic.h"

static int step = 4;
module_param(step, int, 0444);

#define THREADS 4
#define LOOPS 200000

typedef int (*fetch_add_fn)(int i, int *v);

/*
 * One copy of each operation that is a real function: these are the ones
 * that run, and the ones whose instructions are inspected.
 */
static noinline int w_plain(int i, int *v)
{
	return plain_fetch_add(i, v);
}

static noinline int w_llsc(int i, int *v)
{
	return llsc_fetch_add(i, v);
}

static noinline int w_lse(int i, int *v)
{
	return lse_fetch_add(i, v);
}

static noinline void w_my_add(int i, atomic_t *v)
{
	my_add(i, v);
}

/* ---- which instructions are in a function? ---- */
struct insns {
	bool ldr, str, ldx, stx, ldadd, loop;
};

/* How long is a function? kallsyms prints "name+0x0/0x40 [module]". */
static int insn_count(const void *fn)
{
	char buf[KSYM_SYMBOL_LEN];
	unsigned long size;
	char *slash;

	sprint_symbol(buf, (unsigned long)fn);
	slash = strchr(buf, '/');
	if (!slash || sscanf(slash, "/%lx", &size) != 1)
		return 0;
	return size / AARCH64_INSN_SIZE;
}

static struct insns look_at(const void *fn)
{
	const __le32 *p = fn;
	struct insns r = { };
	int n, count = insn_count(fn);

	for (n = 0; n < count; n++) {
		u32 insn = le32_to_cpu(p[n]);

		r.ldr |= aarch64_insn_is_ldr_imm(insn);
		r.str |= aarch64_insn_is_str_imm(insn);
		r.ldx |= aarch64_insn_is_load_ex(insn);
		r.stx |= aarch64_insn_is_store_ex(insn);
		r.ldadd |= aarch64_insn_is_ldadd(insn);
		/* a conditional branch backwards: bit 23 is the sign */
		r.loop |= (aarch64_insn_is_cbnz(insn) ||
			   aarch64_insn_is_bcond(insn)) && (insn & BIT(23));
	}
	return r;
}

/* ---- one thread: values, and what the C code around the asm sees ---- */

/* The operation inlined between two reads, as a real caller would have it. */
#define DEFINE_SEEN(name)						\
static noinline int seen_##name(int *v)					\
{									\
	int before, after;						\
									\
	*v = 10;							\
	before = *v;							\
	name##_fetch_add(1, v);						\
	after = *v;							\
	return after - before;						\
}

DEFINE_SEEN(plain)
DEFINE_SEEN(llsc)
DEFINE_SEEN(lse)

static int check_values(int n, fetch_add_fn fn, int (*seen)(int *v))
{
	static const int cases[][2] = {
		{ 100, 5 }, { 0, -3 }, { -7, 7 }, { INT_MAX, 1 }, { 5, 0 },
		{ 1000000, 123456 },
	};
	int i, v;

	for (i = 0; i < ARRAY_SIZE(cases); i++) {
		int start = cases[i][0], add = cases[i][1];
		int want = (int)((u32)start + (u32)add);
		int old;

		v = start;
		old = fn(add, &v);
		if (old != start || v != want) {
			pr_info("FAIL %d: %d + %d: expected return %d and value %d, got return %d and value %d\n",
				n, start, add, start, want, old, v);
			return -EINVAL;
		}
	}
	if (seen(&v) != 1) {
		pr_info("FAIL %d: C code around the asm does not see the new value: the constraints do not say that *v changes\n",
			n);
		return -EINVAL;
	}
	return 0;
}

/* ---- many threads ---- */
struct job {
	fetch_add_fn fn;
	int *counter;
	atomic_t *mixed;
	bool use_mine;
	u64 sum_old;
	struct completion done;
};

static atomic_t waiting;

static int worker(void *data)
{
	struct job *job = data;
	int k;

	/* start together, or the first thread is done before the last begins */
	atomic_dec(&waiting);
	while (atomic_read(&waiting) > 0)
		cond_resched();

	for (k = 0; k < LOOPS; k++) {
		if (job->fn)
			job->sum_old += (u32)job->fn(1, job->counter);
		else if (job->use_mine)
			w_my_add(1, job->mixed);
		else
			atomic_add(1, job->mixed);
		if (!(k % 4096))
			cond_resched();
	}
	/* not complete() and return: rmmod may free this code right after */
	kthread_complete_and_exit(&job->done, 0);
}

static int run_threads(fetch_add_fn fn, int *counter, atomic_t *mixed, u64 *sum_old)
{
	static struct job jobs[THREADS];
	int k, started;

	atomic_set(&waiting, THREADS);
	for (started = 0; started < THREADS; started++) {
		struct job *job = &jobs[started];
		struct task_struct *t;

		*job = (struct job){ .fn = fn, .counter = counter, .mixed = mixed,
				     .use_mine = started % 2 };
		init_completion(&job->done);
		t = kthread_run(worker, job, "atomtest/%d", started);
		if (IS_ERR(t)) {
			atomic_set(&waiting, 0);
			break;
		}
	}
	*sum_old = 0;
	for (k = 0; k < started; k++) {
		wait_for_completion(&jobs[k].done);
		*sum_old += jobs[k].sum_old;
	}
	return started == THREADS ? 0 : -ENOMEM;
}

/* With i = 1 every old value 0 .. total-1 is handed out exactly once. */
static int check_stress(int n, fetch_add_fn fn)
{
	u64 total = THREADS * LOOPS, sum;
	static int counter;
	int err;

	counter = 0;
	err = run_threads(fn, &counter, NULL, &sum);
	if (err)
		return err;
	if (counter != total) {
		pr_info("FAIL %d: %d threads added %llu in total, but the counter is %d\n",
			n, THREADS, total, counter);
		return -EINVAL;
	}
	if (sum != total * (total - 1) / 2) {
		pr_info("FAIL %d: the counter is right but the returned old values are not (two calls got the same one)\n",
			n);
		return -EINVAL;
	}
	return 0;
}

static int step1(void)
{
	struct insns in = look_at(w_plain);
	u64 sum;
	static int counter;
	int err;

	err = check_values(1, w_plain, seen_plain);
	if (err)
		return err;
	if (!in.ldr || !in.str || in.ldx || in.stx || in.ldadd) {
		pr_info("FAIL 1: plain_fetch_add should be an ordinary ldr and str, nothing atomic\n");
		return -EINVAL;
	}
	/* shown, not judged: how many updates get lost depends on luck */
	counter = 0;
	err = run_threads(w_plain, &counter, NULL, &sum);
	if (err)
		return err;
	pr_info("plain: %d threads x %d: counter = %d, lost %d\n",
		THREADS, LOOPS, counter, THREADS * LOOPS - counter);
	return 0;
}

static int step2(void)
{
	struct insns in = look_at(w_llsc);
	int err;

	if (!in.ldx || !in.stx || in.ldadd) {
		pr_info("FAIL 2: llsc_fetch_add has to use ldxr and stxr\n");
		return -EINVAL;
	}
	/* without the retry the stress test would fail only by luck */
	if (!in.loop) {
		pr_info("FAIL 2: llsc_fetch_add has to try again when stxr reports a failure\n");
		return -EINVAL;
	}
	err = check_values(2, w_llsc, seen_llsc);
	return err ?: check_stress(2, w_llsc);
}

static int step3(void)
{
	struct insns in = look_at(w_lse);
	int err;

	if (!cpu_has_lse()) {
		pr_info("FAIL 3: cpu_has_lse() says no, but the CPU of this VM has LSE\n");
		return -EINVAL;
	}
	/* check before running: an unknown instruction would oops */
	if (!in.ldadd || in.ldx || in.stx) {
		pr_info("FAIL 3: lse_fetch_add has to be one ldadd, without ldxr/stxr\n");
		return -EINVAL;
	}
	err = check_values(3, w_lse, seen_lse);
	return err ?: check_stress(3, w_lse);
}

static int step4(void)
{
	struct insns in = look_at(w_my_add);
	static const int adds[] = { 5, -12, 4096, 0x123456 };
	u64 total = THREADS * LOOPS, sum;
	atomic_t v = ATOMIC_INIT(100);
	int i, want = 100, err;

	if (!in.ldadd || !in.ldx || !in.stx || !in.loop) {
		pr_info("FAIL 4: my_add needs both paths: an LSE one and an ldxr/stxr one\n");
		return -EINVAL;
	}
	for (i = 0; i < ARRAY_SIZE(adds); i++) {
		w_my_add(adds[i], &v);
		want += adds[i];
		if (atomic_read(&v) != want) {
			pr_info("FAIL 4: after my_add(%d): expected %d, got %d\n",
				adds[i], want, atomic_read(&v));
			return -EINVAL;
		}
	}
	atomic_set(&v, 0);
	err = run_threads(NULL, NULL, &v, &sum);
	if (err)
		return err;
	if (atomic_read(&v) != total) {
		pr_info("FAIL 4: my_add() and atomic_add() together: expected %llu, got %d\n",
			total, atomic_read(&v));
		return -EINVAL;
	}
	return 0;
}

static int __init atomtest_init(void)
{
	static int (*const steps[])(void) = { step1, step2, step3, step4 };
	int i;

	for (i = 0; i < step && i < ARRAY_SIZE(steps); i++) {
		if (steps[i]())
			break;
		pr_info("PASS %d\n", i + 1);
	}
	return 0;
}

static void __exit atomtest_exit(void)
{
}

module_init(atomtest_init);
module_exit(atomtest_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Tests the atomic add written in inline assembly");
