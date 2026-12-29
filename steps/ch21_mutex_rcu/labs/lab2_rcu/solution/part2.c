// SPDX-License-Identifier: GPL-2.0
/* Update: the new hop comes from the device and takes a while to load. */
#include "hunt.h"

int part2_read(void)
{
	int hop;

	rcu_read_lock();
	hop = route_hop(rcu_dereference(hunt_route));
	rcu_read_unlock();
	return hop;
}

void part2_update(int hop)
{
	struct route *new = route_new(1, 0), *old;

	if (!new)
		return;
	/* finish the object, then publish it */
	hunt_load(new, hop);
	spin_lock(&hunt_lock);
	old = rcu_replace_pointer(hunt_route, new, lockdep_is_held(&hunt_lock));
	spin_unlock(&hunt_lock);
	synchronize_rcu();
	route_free(old);
}
