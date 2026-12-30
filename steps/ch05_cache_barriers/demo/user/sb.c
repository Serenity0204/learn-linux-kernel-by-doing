// SPDX-License-Identifier: GPL-2.0
/*
 * Store buffering (SB), on the CPU you are sitting at.
 *
 *	thread 0: x = 1; r0 = y;		thread 1: y = 1; r1 = x;
 *
 * In any interleaving of the four operations at least one thread sees the
 * other's store. r0 == 0 and r1 == 0 means a load overtook a store.
 *
 *	build with gcc -O2 -pthread, then run ./a.out and ./a.out mb
 */
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define ROUNDS 1000000

static int x, y, r0, r1, mb;
static int go, done;	/* the round that may start, and that thread 1 finished */

/* Spin: sleeping would let the two sides drift apart. */
static void wait_for(int *flag, int round)
{
	while (__atomic_load_n(flag, __ATOMIC_ACQUIRE) != round)
		;
}

static void side(int *mine, int *other, int *r)
{
	__atomic_store_n(mine, 1, __ATOMIC_RELAXED);
	if (mb)
		__atomic_thread_fence(__ATOMIC_SEQ_CST);	/* smp_mb() */
	else
		__atomic_signal_fence(__ATOMIC_SEQ_CST);	/* barrier() */
	*r = __atomic_load_n(other, __ATOMIC_RELAXED);
}

static void *thread1(void *unused)
{
	int i;

	for (i = 1; i <= ROUNDS; i++) {
		wait_for(&go, i);
		side(&y, &x, &r1);
		__atomic_store_n(&done, i, __ATOMIC_RELEASE);
	}
	return unused;
}

int main(int argc, char **argv)
{
	int i, both_zero = 0;
	pthread_t t;

	mb = argc > 1 && !strcmp(argv[1], "mb");
	pthread_create(&t, NULL, thread1, NULL);
	for (i = 1; i <= ROUNDS; i++) {
		x = 0;
		y = 0;
		__atomic_store_n(&go, i, __ATOMIC_RELEASE);
		side(&x, &y, &r0);
		wait_for(&done, i);
		both_zero += !r0 && !r1;
	}
	pthread_join(t, NULL);
	printf("%s: r0 == r1 == 0 in %d of %d rounds\n",
	       mb ? "with mb" : "no barrier", both_zero, ROUNDS);
	return 0;
}
