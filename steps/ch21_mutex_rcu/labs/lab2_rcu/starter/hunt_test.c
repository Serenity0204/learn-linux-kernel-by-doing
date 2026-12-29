// SPDX-License-Identifier: GPL-2.0
/* Tests one partN.c. You do not need to change this file. */
#include <linux/delay.h>
#include <linux/module.h>

#include "hunt.h"

static int part = 1;
module_param(part, int, 0444);

struct route __rcu *hunt_route;
DEFINE_SPINLOCK(hunt_lock);

static const struct {
	int (*read)(void);
	void (*update)(int hop);
} parts[] = {
	{ part1_read, part1_update }, { part2_read, part2_update },
	{ part3_read, part3_update }, { part4_read, part4_update },
	{ part5_read, part5_update },
};

static bool ok = true;

#define EXPECT(cond, fmt, ...)						\
	do {								\
		if (!(cond)) {						\
			pr_info("hunt: NOTE " fmt "\n", ##__VA_ARGS__);	\
			ok = false;					\
		}							\
	} while (0)

static int seen_during_load = -1;

/* While the "device" is slow, somebody reads. */
void hunt_load(struct route *r, int hop)
{
	msleep(20);
	seen_during_load = parts[part - 1].read();
	WRITE_ONCE(r->hop, hop);
}

static int duel_read(void *arg)
{
	return parts[part - 1].read();
}

static void duel_update(void *arg)
{
	parts[part - 1].update(20);
}

static int __init hunt_init(void)
{
	struct duel d = { .read = duel_read, .update = duel_update };
	struct route *first;
	int now, before;

	if (part < 1 || part > ARRAY_SIZE(parts))
		return -EINVAL;
	first = route_new(1, 10);
	if (!first)
		return -ENOMEM;
	before = keeper_live();
	rcu_assign_pointer(hunt_route, first);

	keeper_faults_reset();
	if (part == 2) {
		/* the reader runs inside hunt_load(), no duel needed */
		parts[part - 1].update(20);
		EXPECT(seen_during_load == 10 || seen_during_load == 20,
		       "a reader saw hop %d while the update was under way",
		       seen_during_load);
	} else {
		keeper_duel(&d);
		EXPECT(d.stopped,
		       "the reader never reached route_hop(): read the hop with it");
		EXPECT(d.value == 10, "the reader got %d, expected 10", d.value);
		EXPECT(!keeper_dead_reads(), "a reader looked at a freed route");
		EXPECT(!keeper_unlocked_reads(),
		       "a route was read outside rcu_read_lock()");
	}
	rcu_barrier();
	now = parts[part - 1].read();
	EXPECT(now == 20, "after the update a reader gets %d, expected 20", now);
	EXPECT(keeper_live() == before, "%d old routes were never freed",
	       keeper_live() - before);
	pr_info("hunt: RESULT %d %s\n", part + 4, ok ? "PASS" : "FAIL");
	return 0;
}

static void __exit hunt_exit(void)
{
	struct route *r = rcu_dereference_protected(hunt_route, true);

	RCU_INIT_POINTER(hunt_route, NULL);
	synchronize_rcu();
	rcu_barrier();	/* in case an update used call_rcu() */
	route_free(r);
}

module_init(hunt_init);
module_exit(hunt_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("five RCU mistakes to find");
