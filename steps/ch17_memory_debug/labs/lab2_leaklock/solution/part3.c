// SPDX-License-Identifier: GPL-2.0
/*
 * Descriptors for a device. The device reads them through the ring, which
 * holds their physical addresses; the driver needs no other list.
 */
#include <linux/io.h>
#include <linux/kmemleak.h>
#include <linux/slab.h>

#include "lab.h"

#define RING_SIZE 32
#define DESC_MAGIC 0x44455343

struct desc {
	u32 magic;
	u32 index;
	u8 data[56];
};

static u64 *ring;

static noinline struct desc *desc_alloc(int i)
{
	struct desc *d = kzalloc(sizeof(*d), GFP_KERNEL);

	if (!d)
		return NULL;
	/*
	 * The only reference left will be a physical address in the ring,
	 * which kmemleak does not recognise as a pointer.
	 */
	kmemleak_not_leak(d);
	d->magic = DESC_MAGIC;
	d->index = i;
	return d;
}

int part3_run(void)
{
	int i;

	ring = kcalloc(RING_SIZE, sizeof(*ring), GFP_KERNEL);
	if (!ring)
		return -ENOMEM;
	for (i = 0; i < RING_SIZE; i++) {
		struct desc *d = desc_alloc(i);

		if (!d)
			return -ENOMEM;
		ring[i] = virt_to_phys(d);
	}
	return 0;
}

/* The device is done: take every descriptor back. */
void part3_exit(void)
{
	int i;

	for (i = 0; ring && i < RING_SIZE; i++) {
		struct desc *d;

		if (!ring[i])
			continue;
		d = phys_to_virt(ring[i]);
		WARN_ON(d->magic != DESC_MAGIC || d->index != i);
		kfree(d);
	}
	kfree(ring);
}
