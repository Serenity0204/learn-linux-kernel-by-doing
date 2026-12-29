// SPDX-License-Identifier: GPL-2.0
/* Tests routes.c. You do not need to change this file. */
#include <linux/delay.h>
#include <linux/module.h>

#include "routes.h"

static int steps = 4;
module_param(steps, int, 0444);

static bool ok;

#define EXPECT(cond, fmt, ...)						\
	do {								\
		if (!(cond)) {						\
			pr_info("routetab: NOTE " fmt "\n", ##__VA_ARGS__); \
			ok = false;					\
		}							\
	} while (0)

static void report(int step)
{
	pr_info("routetab: RESULT %d %s\n", step, ok ? "PASS" : "FAIL");
}

static int lookup(int key)
{
	int hop = -1;
	int ret = route_lookup(key, &hop);

	return ret ? ret : hop;
}

static void test_add_lookup(void)
{
	int i, v, before = keeper_live();

	keeper_faults_reset();
	for (i = 1; i <= 3; i++)
		EXPECT(!route_add(i, i * 10), "route_add(%d) failed", i);
	for (i = 1; i <= 3; i++) {
		v = lookup(i);
		EXPECT(v == i * 10, "lookup(%d) gives %d, expected %d", i, v, i * 10);
	}
	EXPECT(lookup(9) == -ENOENT, "lookup of a missing key does not give -ENOENT");
	EXPECT(keeper_live() == before + 3, "3 adds made %d routes", keeper_live() - before);
	EXPECT(!keeper_unlocked_reads(), "lookup reads a route outside rcu_read_lock()");
}

static int duel_key;

static int read_one(void *arg)
{
	return lookup(duel_key);
}

static void update_one(void *arg)
{
	route_update(duel_key, 100);
}

static int seen_meanwhile;

static void look_meanwhile(void *arg)
{
	seen_meanwhile = lookup(duel_key);
}

static void test_update(void)
{
	struct duel d = { .read = read_one, .update = update_one,
			  .meanwhile = look_meanwhile };
	int before;

	route_add(4, 40);
	before = keeper_live();
	duel_key = 4;
	keeper_faults_reset();
	keeper_duel(&d);
	rcu_barrier();

	EXPECT(d.stopped, "lookup(4) never reached route_hop()");
	EXPECT(!keeper_dead_reads(), "a reader was looking at a route while it was freed");
	EXPECT(d.value == 40,
	       "the reader that came first got %d, expected the old value 40", d.value);
	EXPECT(seen_meanwhile == 100,
	       "a lookup during the update got %d, expected the new value 100",
	       seen_meanwhile);
	EXPECT(lookup(4) == 100, "after the update lookup gives %d", lookup(4));
	EXPECT(keeper_live() == before, "the update leaves %d routes behind",
	       keeper_live() - before);
	EXPECT(route_update(9, 1) == -ENOENT, "update of a missing key");
	EXPECT(keeper_live() == before, "a failed update leaks a route");
}

static int del_ret;

static void del_one(void *arg)
{
	del_ret = route_del(duel_key);
}

static void test_delete(void)
{
	struct duel d = { .read = read_one, .update = del_one };
	int before;

	route_add(5, 50);
	before = keeper_live();
	duel_key = 5;
	del_ret = -1;
	keeper_faults_reset();
	keeper_duel(&d);
	rcu_barrier();

	EXPECT(d.stopped, "lookup(5) never reached route_hop()");
	EXPECT(!del_ret, "route_del() returned %d", del_ret);
	EXPECT(d.update_first, "route_del() waited for the reader; it must return at once");
	EXPECT(!keeper_dead_reads(), "a reader was looking at a route while it was freed");
	EXPECT(d.value == 50, "the reader that came first got %d, expected 50", d.value);
	EXPECT(lookup(5) == -ENOENT, "the deleted route can still be found");
	EXPECT(keeper_live() == before - 1, "the deleted route was not freed");
	EXPECT(route_del(5) == -ENOENT, "deleting twice does not give -ENOENT");
}

#define RUN(step, fn)			\
	do {				\
		ok = true;		\
		fn();			\
		report(step);		\
	} while (0)

static int __init routes_test_init(void)
{
	if (steps >= 1)
		RUN(1, test_add_lookup);
	if (steps >= 2)
		RUN(2, test_update);
	if (steps >= 3)
		RUN(3, test_delete);
	return 0;
}

/* Step 4: unload while a reader is busy and a deleted route is still waiting. */
static void __exit routes_test_exit(void)
{
	if (steps >= 4) {
		if (route_add(6, 60) || route_add(7, 70))
			pr_info("routetab: EMPTY route_add() failed, nothing to free\n");
		keeper_hold_reader(500);
		route_del(7);
	}
	routes_exit();
}

module_init(routes_test_init);
module_exit(routes_test_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("a routing table read under RCU");
