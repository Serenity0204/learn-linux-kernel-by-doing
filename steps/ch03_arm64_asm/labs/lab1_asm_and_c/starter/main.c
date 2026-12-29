// SPDX-License-Identifier: GPL-2.0
/* The test program. Every case runs in a child process, so a crash is one ✗. */
#include <limits.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "lab.h"

#define noinline_fn __attribute__((noinline, noclone))

unsigned long check_call(long a0, long a1, long a2, void *fn, long *ret);
int walk_from(unsigned long *lr, int max, void *fp);
extern char check_call_return[];
extern unsigned long *check_call_fp;	/* x29 inside check_call */

#define FAIL(...) do {			\
	printf("    ");			\
	printf(__VA_ARGS__);		\
	printf("\n");			\
	exit(1);			\
} while (0)

/* Call through check_call() and complain about any register that changed. */
static long checked(const char *name, void *fn, long a0, long a1, long a2)
{
	long ret = 0;
	unsigned long bad = check_call(a0, a1, a2, fn, &ret);

	for (int i = 0; i < 10; i++)
		if (bad & (1UL << i))
			FAIL("%s changed x%d, which a function must preserve", name, 19 + i);
	if (bad & (1UL << 10))
		FAIL("%s did not restore x29 (the frame pointer)", name);
	if (bad & (1UL << 11))
		FAIL("%s returned with a different sp", name);
	return ret;
}

static void one_max(const char *what, const long *a, size_t n, long want)
{
	long got = checked("max_array", max_array, (long)a, n, 0);

	if (got != want)
		FAIL("max_array, %s: expected %ld, got %ld", what, want, got);
}

static void step1(void)
{
	static const long mixed[] = { 3, 9, 2, -4 };
	static const long neg[] = { -5, -2, -9 };
	static const long first[] = { 50, 4, 3 };
	static const long last[] = { 1, 2, 3, 4, 100 };
	static const long ends[] = { LONG_MIN, -1, LONG_MAX, 0 };
	static const long guard[] = { 1, 2, 999 };
	static const long one[] = { -7 };

	one_max("{3, 9, 2, -4}", mixed, 4, 9);
	one_max("all negative {-5, -2, -9}", neg, 3, -2);
	one_max("one element {-7}", one, 1, -7);
	one_max("empty array (n = 0)", guard, 0, LONG_MIN);
	one_max("largest first", first, 3, 50);
	one_max("largest last", last, 5, 100);
	one_max("LONG_MIN and LONG_MAX", ends, 4, LONG_MAX);
	one_max("n = 2 of {1, 2, 999}", guard, 2, 2);
}

/* What the callback of step 2 saw. */
static int calls;
static long seen[8];

static noinline_fn long times10(long v)
{
	unsigned long sp;
	unsigned long *fp = __builtin_frame_address(0);
	unsigned long *caller;
	long ret = v * 10;

	asm volatile("mov %0, sp" : "=r" (sp));
	if (sp % 16)
		FAIL("sp is 0x%lx inside f: not a multiple of 16 at the call", sp);
	if (calls < 8)
		seen[calls] = v;
	calls++;

	/* fp[0]: the frame record of sum_map; fp[1]: where f returns to */
	if (fp[1] < (unsigned long)sum_map || fp[1] > (unsigned long)sum_map + 256)
		FAIL("f was not called with bl/blr from inside sum_map");
	caller = (unsigned long *)fp[0];
	if (caller == check_call_fp)
		FAIL("sum_map has no frame record: x29 still points to its caller's");
	if ((unsigned long)caller % 16 || caller < fp || caller > fp + 512)
		FAIL("x29 inside sum_map is 0x%lx: not a frame record on the stack",
		     (unsigned long)caller);
	if (caller[1] != (unsigned long)check_call_return ||
	    (unsigned long *)caller[0] != check_call_fp)
		FAIL("the frame record of sum_map does not hold the caller's x29 and x30");

	/* use the right every callee has: destroy x1-x18 and the flags */
	asm volatile(
		"mov x1, #-1\n mov x2, #-1\n mov x3, #-1\n mov x4, #-1\n"
		"mov x5, #-1\n mov x6, #-1\n mov x7, #-1\n mov x8, #-1\n"
		"mov x9, #-1\n mov x10, #-1\n mov x11, #-1\n mov x12, #-1\n"
		"mov x13, #-1\n mov x14, #-1\n mov x15, #-1\n mov x16, #-1\n"
		"mov x17, #-1\n mov x18, #-1\n cmp x1, #0"
		: : : "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
		"x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "x18", "cc");
	return ret;
}

static void one_sum(const long *a, int n, long want)
{
	long got;

	calls = 0;
	got = checked("sum_map", sum_map, (long)a, n, (long)times10);
	if (calls != n)
		FAIL("sum_map with n = %d called f %d times", n, calls);
	for (int i = 0; i < n; i++)
		if (seen[i] != a[i])
			FAIL("call %d of f: expected argument %ld, got %ld", i, a[i], seen[i]);
	if (got != want)
		FAIL("sum_map with n = %d: expected %ld, got %ld", n, want, got);
}

static void step2(void)
{
	static const long a[] = { 1, -2, 3, 40, 5 };

	one_sum(a, 5, 470);
	one_sum(a, 1, 10);
	one_sum(a, 0, 0);
}

/* Step 3: main -> outer -> middle -> inner -> walk_frames. */
static unsigned long want_lr[3], got_lr[16];
static int got_n, limit;

static noinline_fn void inner(void)
{
	want_lr[0] = (unsigned long)__builtin_return_address(0);
	got_n = walk_frames(got_lr, limit);
}

static noinline_fn void middle(void)
{
	want_lr[1] = (unsigned long)__builtin_return_address(0);
	inner();
}

static noinline_fn void outer(void)
{
	want_lr[2] = (unsigned long)__builtin_return_address(0);
	middle();
}

static void step3(void)
{
	/* three hand-made records, the last one ends the chain */
	unsigned long rec[3][2] = {
		{ (unsigned long)rec[1], 0x111 },
		{ (unsigned long)rec[2], 0x222 },
		{ 0, 0x333 },
	};
	unsigned long lr[8] = { 0 };
	long ret;
	int n;

	n = walk_from(lr, 8, rec);
	if (n != 3 || lr[0] != 0x111 || lr[1] != 0x222 || lr[2] != 0x333)
		FAIL("3 records: expected 0x111 0x222 0x333, got %d: 0x%lx 0x%lx 0x%lx",
		     n, lr[0], lr[1], lr[2]);
	memset(lr, 0, sizeof(lr));
	n = walk_from(lr, 2, rec);
	if (n != 2 || lr[2] != 0)
		FAIL("max = 2: expected 2 entries, got %d, lr[2] = 0x%lx", n, lr[2]);
	n = walk_from(lr, 8, NULL);
	if (n != 0)
		FAIL("x29 = 0: expected 0 entries, got %d", n);

	limit = 16;
	outer();
	if (got_n < 3)
		FAIL("called from inner(): expected at least 3 entries, got %d", got_n);
	for (int i = 0; i < 3; i++)
		if (got_lr[i] != want_lr[i])
			FAIL("entry %d: expected 0x%lx, got 0x%lx", i, want_lr[i], got_lr[i]);
	ret = 0;
	if (check_call((long)got_lr, 16, 0, walk_frames, &ret))
		FAIL("walk_frames changed a register it must preserve");
}

int main(int argc, char **argv)
{
	static const struct {
		const char *title;
		void (*run)(void);
	} steps[] = {
		{ "max_array：在汇编里找最大值", step1 },
		{ "sum_map：汇编调用 C 函数", step2 },
		{ "walk_frames：顺着 x29 走调用链", step3 },
	};
	int last = argc > 1 ? atoi(argv[1]) : 3;

	setvbuf(stdout, NULL, _IONBF, 0);
	/* "lab1 -d 2": run step 2 in this process, for gdb */
	if (argc > 2 && !strcmp(argv[1], "-d")) {
		steps[(atoi(argv[2]) - 1) % 3].run();
		return 0;
	}
	for (int i = 0; i < 3 && i < last; i++) {
		char buf[2048];
		int fd[2], status, len = 0, r;
		pid_t pid;

		if (pipe(fd))
			return 2;
		pid = fork();
		if (pid == 0) {
			dup2(fd[1], 1);
			close(fd[0]);
			alarm(5);
			steps[i].run();
			_exit(0);
		}
		close(fd[1]);
		while ((r = read(fd[0], buf + len, sizeof(buf) - len)) > 0)
			len += r;
		close(fd[0]);
		waitpid(pid, &status, 0);
		if (WIFEXITED(status) && !WEXITSTATUS(status)) {
			printf("✓ 第 %d 步：%s\n", i + 1, steps[i].title);
			continue;
		}
		printf("✗ 第 %d 步：%s\n%.*s", i + 1, steps[i].title, len, buf);
		if (WIFSIGNALED(status))
			printf("    killed: %s%s\n", strsignal(WTERMSIG(status)),
			       WTERMSIG(status) == SIGALRM ? " (an endless loop?)" : "");
		return 1;
	}
	return 0;
}
