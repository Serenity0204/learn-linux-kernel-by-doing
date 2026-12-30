// SPDX-License-Identifier: GPL-2.0
/*
 * Given: the tests, run by insmod. 'last' is the last step to test.
 * Step 4 compares your fifo with the kernel's, which is why kfifo appears here
 * and must not appear in myfifo.c.
 */
#include <linux/completion.h>
#include <linux/kfifo.h>
#include <linux/kthread.h>
#include <linux/limits.h>
#include <linux/module.h>
#include <linux/prandom.h>
#include <linux/sched.h>
#include <linux/slab.h>

#include "myfifo.h"

static int last = 4;
module_param(last, int, 0444);

#define CHECK(cond, fmt, ...)							\
do {										\
	if (!(cond)) {								\
		pr_info("myfifo: FAIL " fmt "\n", ##__VA_ARGS__);		\
		return false;							\
	}									\
} while (0)

/* ---- the trace of fifo_load_acquire() and friends ---- */
static struct task_struct *traced;
static char ops[32];
static const void *addrs[32];
static int nops;
static bool early;	/* an index changed before its release */

void trace_op(char op, const void *addr)
{
	if (traced != current || nops >= ARRAY_SIZE(ops) - 1)
		return;
	/* both indices start at 6 where the order is checked */
	if (op == 'R' && *(const unsigned int *)addr != 6)
		early = true;
	ops[nops] = op;
	addrs[nops++] = addr;
}

static void trace_start(void)
{
	memset(ops, 0, sizeof(ops));
	nops = 0;
	early = false;
	traced = current;
}

/*
 * The other side's index must be read with acquire before the data is touched,
 * our own index published with release after the last copy.
 */
static bool check_order(const char *who, const void *other, const void *own)
{
	int i, copy = -1, last_copy = -1, acq = -1, rel = -1, nrel = 0;

	traced = NULL;
	for (i = 0; i < nops; i++) {
		if (ops[i] == 'C') {
			if (copy < 0)
				copy = i;
			last_copy = i;
		} else if (ops[i] == 'A' && addrs[i] == other && acq < 0) {
			acq = i;
		} else if (ops[i] == 'R' && addrs[i] == own) {
			rel = i;
			nrel++;
		}
	}
	CHECK(copy >= 0, "%s: no fifo_memcpy()", who);
	CHECK(!early,
	      "%s: its own index was written before fifo_store_release(), which publishes it too early",
	      who);
	CHECK(acq >= 0 && acq < copy,
	      "%s: fifo_load_acquire() of the other index must come before the copy (saw %s)",
	      who, ops);
	CHECK(nrel == 1 && rel > last_copy,
	      "%s: one fifo_store_release() of its own index, after the copy (saw %s)",
	      who, ops);
	return true;
}

/* ---- step 1: the index arithmetic ---- */
static bool test_index(void)
{
	static const unsigned int start[] = { 0, 5, UINT_MAX - 2 };
	struct myfifo f;
	int i;

	CHECK(myfifo_init(&f, 100) == 0, "init(100) must succeed");
	CHECK(f.size == 128 && f.mask == 127, "init(100): size %u mask %u, expected 128 127",
	      f.size, f.mask);
	myfifo_destroy(&f);
	CHECK(myfifo_init(&f, 1) == -EINVAL, "init(1) must return -EINVAL");
	CHECK(myfifo_init(&f, 8) == 0 && f.buf, "init(8) must allocate a buffer");
	CHECK(f.size == 8 && f.in == 0 && f.out == 0, "init(8): wrong size or indices");

	for (i = 0; i < ARRAY_SIZE(start); i++) {
		f.out = start[i];
		f.in = start[i] + 6;	/* may wrap around to a small number */
		CHECK(myfifo_len(&f) == 6 && myfifo_avail(&f) == 2,
		      "in=%u out=%u: len %u avail %u, expected 6 2",
		      f.in, f.out, myfifo_len(&f), myfifo_avail(&f));
		f.in = start[i] + 8;
		CHECK(myfifo_len(&f) == 8 && myfifo_avail(&f) == 0,
		      "a full fifo: len %u avail %u", myfifo_len(&f), myfifo_avail(&f));
	}
	myfifo_destroy(&f);
	return true;
}

/* ---- step 2: copying, in two pieces at the end of the buffer ---- */
static bool test_copy(void)
{
	static const unsigned int start[] = { 0, 6, UINT_MAX - 2 };
	static const char msg[] = "abcdefghij";
	struct myfifo f;
	char out[16];
	unsigned int n, s;
	int i, j;

	CHECK(myfifo_init(&f, 8) == 0, "init(8) failed");
	for (i = 0; i < ARRAY_SIZE(start); i++) {
		s = start[i];
		f.in = s;
		f.out = s;
		n = myfifo_in(&f, msg, 5);
		CHECK(n == 5, "in=out=%u: in(5) returned %u", s, n);
		CHECK(f.in == s + 5 && f.out == s,
		      "indices only grow and are not masked: in=%u out=%u, started at %u",
		      f.in, f.out, s);
		for (j = 0; j < 5; j++)
			CHECK(f.buf[(s + j) & 7] == msg[j],
			      "in=out=%u: byte %d is not at buf[%u]", s, j, (s + j) & 7);
		n = myfifo_in(&f, msg + 5, 5);
		CHECK(n == 3, "only 3 bytes are free: in(5) returned %u", n);
		n = myfifo_in(&f, msg, 1);
		CHECK(n == 0 && f.in == s + 8, "a full fifo takes nothing");
		memset(out, 0, sizeof(out));
		n = myfifo_out(&f, out, 6);
		CHECK(n == 6 && !memcmp(out, "abcdef", 6), "out(6) returned %u, \"%.6s\"", n, out);
		n = myfifo_out(&f, out, 16);
		CHECK(n == 2 && !memcmp(out, "gh", 2), "out(16) returned %u, expected 2", n);
		CHECK(f.out == s + 8 && myfifo_out(&f, out, 1) == 0, "an empty fifo gives nothing");
	}
	myfifo_destroy(&f);
	return true;
}

/* ---- step 3: the order of the operations, then two threads ---- */
#define STREAM	(2 * 1024 * 1024)

static struct myfifo stream;
static DECLARE_COMPLETION(produced);
static bool abandon;

static u8 byte_at(unsigned int i)
{
	return i % 251;
}

static int producer(void *arg)
{
	u8 chunk[23];
	unsigned int sent = 0, i, n, want;

	while (sent < STREAM && !READ_ONCE(abandon)) {
		want = min_t(unsigned int, 1 + sent % sizeof(chunk), STREAM - sent);
		for (i = 0; i < want; i++)
			chunk[i] = byte_at(sent + i);
		n = myfifo_in(&stream, chunk, want);
		sent += n;
		cond_resched();
	}
	/* not complete() and return: rmmod may free this code right after */
	kthread_complete_and_exit(&produced, 0);
}

static bool test_stream(void)
{
	unsigned int got = 0, i, n, bad = 0, idle = 0;
	struct task_struct *t;
	u8 chunk[17];

	CHECK(myfifo_init(&stream, 64) == 0, "init(64) failed");
	stream.in = UINT_MAX - 100;
	stream.out = UINT_MAX - 100;
	t = kthread_run(producer, NULL, "myfifo-producer");
	CHECK(!IS_ERR(t), "no producer thread");

	while (got < STREAM && !bad) {
		n = myfifo_out(&stream, chunk, sizeof(chunk));
		for (i = 0; i < n && !bad; i++)
			if (chunk[i] != byte_at(got + i))
				bad = got + i + 1;
		got += n;
		/* about ten seconds without a single byte: give up */
		idle = n ? 0 : idle + 1;
		if (idle > 1000000)
			break;
		cond_resched();
	}
	WRITE_ONCE(abandon, true);
	wait_for_completion(&produced);
	myfifo_destroy(&stream);
	CHECK(!bad, "two threads: wrong byte at offset %u", bad - 1);
	CHECK(got == STREAM, "two threads: stuck after %u bytes", got);
	return true;
}

static bool test_order(void)
{
	struct myfifo f;
	char data[8] = "abcdefg";

	CHECK(myfifo_init(&f, 8) == 0, "init(8) failed");
	f.in = 6;
	f.out = 6;
	trace_start();
	myfifo_in(&f, data, 5);
	if (!check_order("myfifo_in", &f.out, &f.in))
		return false;
	trace_start();
	myfifo_out(&f, data, 5);
	if (!check_order("myfifo_out", &f.in, &f.out))
		return false;
	myfifo_destroy(&f);
	return true;
}

static bool test_barriers(void)
{
	return test_order() && test_stream();
}

/* ---- step 4: the same random operations on yours and on the kernel's ---- */
static bool test_compare(void)
{
	DECLARE_KFIFO_PTR(k, u8);
	struct rnd_state rnd;
	struct myfifo f;
	u8 src[48], a[48], b[48];
	unsigned int n, mine, ref;
	int round, i, op;

	CHECK(myfifo_init(&f, 20) == 0, "init(20) failed");
	CHECK(!kfifo_alloc(&k, 20, GFP_KERNEL), "kfifo_alloc failed");
	/* peek reads the other side's index too: the same order, no release */
	f.in = 11;
	f.out = 6;
	trace_start();
	myfifo_peek(&f, a, 5);
	traced = NULL;
	CHECK(nops >= 2 && ops[0] == 'A' && addrs[0] == &f.in && !strchr(ops, 'R'),
	      "peek: fifo_load_acquire() of in, then the copy, no release (saw %s)", ops);
	f.in = 0;
	f.out = 0;
	prandom_seed_state(&rnd, 2026);
	for (round = 0; round < 20000; round++) {
		op = prandom_u32_state(&rnd) % 4;
		n = prandom_u32_state(&rnd) % sizeof(src);
		mine = 0;
		ref = 0;
		memset(a, 0, sizeof(a));
		memset(b, 0, sizeof(b));
		switch (op) {
		case 0:
			for (i = 0; i < n; i++)
				src[i] = prandom_u32_state(&rnd);
			mine = myfifo_in(&f, src, n);
			ref = kfifo_in(&k, src, n);
			break;
		case 1:
			mine = myfifo_out(&f, a, n);
			ref = kfifo_out(&k, b, n);
			break;
		case 2:
			mine = myfifo_peek(&f, a, n);
			ref = kfifo_out_peek(&k, b, n);
			break;
		default:
			n %= 8;
			mine = min(n, kfifo_len(&k));
			ref = mine;
			CHECK(myfifo_skip(&f, n) == ref, "round %d: skip(%u) differs", round, n);
			kfifo_skip_count(&k, ref);
		}
		CHECK(mine == ref && !memcmp(a, b, sizeof(a)) &&
		      myfifo_len(&f) == kfifo_len(&k),
		      "round %d, op %d, n %u: you %u (len %u), kfifo %u (len %u)",
		      round, op, n, mine, myfifo_len(&f), ref, kfifo_len(&k));
	}
	kfifo_free(&k);
	myfifo_destroy(&f);
	return true;
}

static int __init harness_init(void)
{
	static bool (* const tests[])(void) = {
		test_index, test_copy, test_barriers, test_compare,
	};
	int i;

	/* A failed test leaves its buffer behind, that is all. */
	for (i = 0; i < ARRAY_SIZE(tests) && i < last; i++) {
		if (!tests[i]())
			break;
		pr_info("myfifo: step %d ok\n", i + 1);
	}
	traced = NULL;
	return 0;
}

static void __exit harness_exit(void)
{
}

module_init(harness_init);
module_exit(harness_exit);
MODULE_DESCRIPTION("a single producer, single consumer byte fifo, and its tests");
MODULE_LICENSE("GPL");
