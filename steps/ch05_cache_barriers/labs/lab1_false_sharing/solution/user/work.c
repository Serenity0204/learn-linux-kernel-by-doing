// SPDX-License-Identifier: GPL-2.0
#define _GNU_SOURCE
#include <sched.h>
#include <stdlib.h>
#include "fs.h"

/* Make the calling thread run on this CPU only. */
void pin_to_cpu(int cpu)
{
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	sched_setaffinity(0, sizeof(set), &set);
}

/* Add 1 to *counter, "times" times, each addition one atomic operation. */
void count_up(uint64_t *counter, long times)
{
	long i;

	for (i = 0; i < times; i++)
		__atomic_fetch_add(counter, 1, __ATOMIC_RELAXED);
}

/*
 * The chain for the latency test: n slots, one per cache line, slot i is at
 * slot[i * LINE / sizeof(void *)]. Each slot holds the address of the next.
 * Starting anywhere, following the pointers must visit all n slots once and
 * come back (one single cycle), in an order the prefetcher cannot guess.
 */
void build_chain(void **slot, size_t n, unsigned int seed)
{
	size_t stride = LINE / sizeof(void *), i, j, t;
	size_t *order = malloc(n * sizeof(*order));

	if (!order)
		return;
	for (i = 0; i < n; i++)
		order[i] = i;
	/* Sattolo's shuffle: following i -> order[i] is one cycle of length n. */
	for (i = n - 1; i > 0; i--) {
		j = rand_r(&seed) % i;
		t = order[i];
		order[i] = order[j];
		order[j] = t;
	}
	for (i = 0; i < n; i++)
		slot[i * stride] = &slot[order[i] * stride];
	free(order);
}
