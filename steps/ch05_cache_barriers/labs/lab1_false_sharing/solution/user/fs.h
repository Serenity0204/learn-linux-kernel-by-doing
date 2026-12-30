/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by bench.c (the test bench, leave it alone) and work.c (yours). */
#ifndef FS_H
#define FS_H

#include <stddef.h>
#include <stdint.h>

#define LINE	64	/* what the kernel calls SMP_CACHE_BYTES on x86-64 and arm64 */

/* Step 2: two counters, each written by its own thread. */
struct counters {
	uint64_t a;
	uint64_t b __attribute__((aligned(LINE)));
};

/* Step 3: one thread reads limit and mask all the time, another counts. */
struct device {
	uint64_t limit;		/* written once, then only read */
	uint64_t mask;		/* written once, then only read */
	/* written for every packet: on a line of its own */
	uint64_t packets __attribute__((aligned(LINE)));
};

/* work.c */
void pin_to_cpu(int cpu);
void count_up(uint64_t *counter, long times);
void build_chain(void **slot, size_t n, unsigned int seed);

#endif
