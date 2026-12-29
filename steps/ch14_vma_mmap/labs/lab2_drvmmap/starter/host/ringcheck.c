// SPDX-License-Identifier: GPL-2.0
/*
 * ringcheck: run your ring_pop() on the host under ThreadSanitizer.
 *
 * A thread plays the driver, with the same ordering as ring_fill(). TSan does
 * not wait for the CPU to really reorder: it reports any record that is read or
 * overwritten without a release/acquire pair in between.
 */
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>

#include "consume.h"

#define TOTAL	100000

static struct lkdr_hdr hdr;
static struct lkdr_rec slots[LKDR_NSLOTS];

static void *producer(void *unused)
{
	__u32 head = 0;

	while (head < TOTAL) {
		__u32 tail = __atomic_load_n(&hdr.tail, __ATOMIC_ACQUIRE);

		if (head - tail >= LKDR_NSLOTS) {
			sched_yield();
			continue;
		}
		slots[head % LKDR_NSLOTS].seq = head;
		slots[head % LKDR_NSLOTS].square = head * head;
		head++;
		__atomic_store_n(&hdr.head, head, __ATOMIC_RELEASE);
	}
	return NULL;
}

int main(void)
{
	struct lkdr_rec r;
	__u32 next = 0;
	long idle = 0;
	pthread_t t;

	if (pthread_create(&t, NULL, producer, NULL))
		return 1;
	while (next < TOTAL) {
		if (!ring_pop(&hdr, slots, &r)) {
			if (++idle > 10000000) {
				printf("stuck after %u records: ring_pop() is empty\n", next);
				exit(1);
			}
			sched_yield();
			continue;
		}
		idle = 0;
		if (r.seq != next) {
			printf("record %u: got seq %u\n", next, r.seq);
			exit(1);
		}
		next++;
	}
	pthread_join(t, NULL);
	printf("%u records consumed\n", next);
	return 0;
}
