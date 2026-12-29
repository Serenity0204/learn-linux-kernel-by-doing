// SPDX-License-Identifier: GPL-2.0
/* Read: get the pointer under the lock, then work with it. */
#include "hunt.h"

int part4_read(void)
{
	int hop;

	rcu_read_lock();
	/* the pointer is good only until rcu_read_unlock() */
	hop = route_hop(rcu_dereference(hunt_route));
	rcu_read_unlock();
	return hop;
}

void part4_update(int hop)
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
