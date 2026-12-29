// SPDX-License-Identifier: GPL-2.0
/* Read: print the route into a string. Returns the hop. */
#include <linux/kernel.h>

#include "hunt.h"

int part1_read(void)
{
	struct route *r;
	char *line;
	int hop;

	rcu_read_lock();
	r = rcu_dereference(hunt_route);
	hop = route_hop(r);
	/* a reader must not sleep */
	line = kasprintf(GFP_ATOMIC, "route %d via %d", r->key, hop);
	rcu_read_unlock();

	if (line)
		pr_debug("%s\n", line);
	kfree(line);
	return hop;
}

void part1_update(int hop)
{
	struct route *new = route_new(1, hop), *old;

	if (!new)
		return;
	spin_lock(&hunt_lock);
	old = rcu_replace_pointer(hunt_route, new, lockdep_is_held(&hunt_lock));
	spin_unlock(&hunt_lock);
	synchronize_rcu();
	route_free(old);
}
