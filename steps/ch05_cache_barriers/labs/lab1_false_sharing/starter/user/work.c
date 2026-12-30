// SPDX-License-Identifier: GPL-2.0
#define _GNU_SOURCE
#include <sched.h>
#include <stdlib.h>
#include "fs.h"

/* Make the calling thread run on this CPU only. */
void pin_to_cpu(int cpu)
{
	/* TODO(1): sched_setaffinity() on the calling thread (pid 0) */
	(void)cpu;
}

/* Add 1 to *counter, "times" times, each addition one atomic operation. */
void count_up(uint64_t *counter, long times)
{
	/* TODO(1): __atomic_fetch_add() with __ATOMIC_RELAXED */
	(void)counter;
	(void)times;
}

/*
 * The chain for the latency test: n slots, one per cache line, slot i is at
 * slot[i * LINE / sizeof(void *)]. Each slot holds the address of the next.
 * Starting anywhere, following the pointers must visit all n slots once and
 * come back (one single cycle), in an order the prefetcher cannot guess.
 */
void build_chain(void **slot, size_t n, unsigned int seed)
{
	/* TODO(4) */
	(void)slot;
	(void)n;
	(void)seed;
}
