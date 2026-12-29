/* SPDX-License-Identifier: GPL-2.0 */
#ifndef LAB_H
#define LAB_H

#include <stddef.h>

/* Step 1: the largest of a[0..n-1], signed; LONG_MIN if n is 0. */
long max_array(const long *a, size_t n);

/* Step 2: f(a[0]) + f(a[1]) + ... + f(a[n-1]), calling f in this order. */
long sum_map(const long *a, size_t n, long (*f)(long));

/*
 * Step 3: follow the chain of frame records that starts at x29, store the
 * saved return addresses in lr[], stop at a zero frame pointer or after max
 * entries, and return how many were stored.
 */
int walk_frames(unsigned long *lr, int max);

#endif
