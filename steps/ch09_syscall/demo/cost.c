// SPDX-License-Identifier: GPL-2.0
/* How much dearer is a system call than a call into the vDSO? */
#include <stdio.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define CALLS	200000
#define ROUNDS	5

static long long now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000LL + t.tv_nsec;
}

static void vdso_clock(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);	/* stays in user space */
}

static void syscall_clock(void)
{
	struct timespec t;

	syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);	/* enters */
}

static void syscall_getppid(void)
{
	syscall(SYS_getppid);
}

/* The best of a few rounds: the least disturbed one. */
static long long best(void (*fn)(void))
{
	long long t, min = 0;
	int r, i;

	for (r = 0; r < ROUNDS; r++) {
		t = now();
		for (i = 0; i < CALLS; i++)
			fn();
		t = now() - t;
		if (!min || t < min)
			min = t;
	}
	return min / CALLS;
}

int main(void)
{
	long long v = best(vdso_clock), s = best(syscall_clock);
	long long g = best(syscall_getppid);

	printf("clock_gettime, vDSO     %5lld ns\n", v);
	printf("clock_gettime, syscall  %5lld ns\n", s);
	printf("getppid, syscall        %5lld ns\n", g);
	printf("syscall / vDSO = %.1f\n", (double)s / v);
	return 0;
}
