// SPDX-License-Identifier: GPL-2.0
/* Update: swap in the new route and get rid of the old one. */
#include "hunt.h"

int part3_read(void)
{
	int hop;

	rcu_read_lock();
	hop = route_hop(rcu_dereference(hunt_route));
	rcu_read_unlock();
	return hop;
}

void part3_update(int hop)
{
	struct route *new = route_new(1, hop), *old;

	if (!new)
		return;
	spin_lock(&hunt_lock);
	old = rcu_replace_pointer(hunt_route, new, lockdep_is_held(&hunt_lock));
	spin_unlock(&hunt_lock);
	synchronize_rcu();	/* wait for the readers that may hold it */
	route_free(old);
}
