// SPDX-License-Identifier: GPL-2.0
/* The table. Readers use RCU, writers take routes_lock among themselves. */
#include <linux/spinlock.h>

#include "routes.h"

static __maybe_unused LIST_HEAD(routes);
static __maybe_unused DEFINE_SPINLOCK(routes_lock);	/* for the writers only */

int route_add(int key, int hop)
{
	/* TODO(1): make a route with route_new() and publish it */
	return -ENOSYS;
}

int route_lookup(int key, int *hop)
{
	/* TODO(1): find the route without taking routes_lock, read it with route_hop() */
	return -ENOENT;
}

int route_update(int key, int hop)
{
	/* TODO(2): change a route that readers may be looking at */
	return -ENOENT;
}

int route_del(int key)
{
	/* TODO(3): remove a route; the caller does not want to wait */
	return -ENOENT;
}

void routes_exit(void)
{
	/* TODO(4): free everything before the module's code goes away */
}
