// SPDX-License-Identifier: GPL-2.0
/* The table. Readers use RCU, writers take routes_lock among themselves. */
#include <linux/spinlock.h>

#include "routes.h"

static LIST_HEAD(routes);
static DEFINE_SPINLOCK(routes_lock);	/* for the writers only */

/* the caller holds routes_lock */
static struct route *find_locked(int key)
{
	struct route *r;

	list_for_each_entry(r, &routes, node)
		if (r->key == key)
			return r;
	return NULL;
}

int route_add(int key, int hop)
{
	struct route *r = route_new(key, hop);

	if (!r)
		return -ENOMEM;
	spin_lock(&routes_lock);
	list_add_rcu(&r->node, &routes);
	spin_unlock(&routes_lock);
	return 0;
}

int route_lookup(int key, int *hop)
{
	struct route *r;
	int ret = -ENOENT;

	rcu_read_lock();
	list_for_each_entry_rcu(r, &routes, node) {
		if (r->key == key) {
			*hop = route_hop(r);
			ret = 0;
			break;
		}
	}
	rcu_read_unlock();
	return ret;
}

int route_update(int key, int hop)
{
	struct route *old, *new = route_new(key, hop);	/* may sleep: before the lock */

	if (!new)
		return -ENOMEM;
	spin_lock(&routes_lock);
	old = find_locked(key);
	if (old)
		list_replace_rcu(&old->node, &new->node);
	spin_unlock(&routes_lock);
	if (!old) {
		route_free(new);	/* never published: free at once */
		return -ENOENT;
	}
	synchronize_rcu();
	route_free(old);
	return 0;
}

static void route_reclaim(struct rcu_head *head)
{
	route_free(container_of(head, struct route, rcu));
}

int route_del(int key)
{
	struct route *r;

	spin_lock(&routes_lock);
	r = find_locked(key);
	if (r)
		list_del_rcu(&r->node);
	spin_unlock(&routes_lock);
	if (!r)
		return -ENOENT;
	call_rcu(&r->rcu, route_reclaim);
	return 0;
}

void routes_exit(void)
{
	struct route *r, *tmp;

	spin_lock(&routes_lock);
	list_for_each_entry_safe(r, tmp, &routes, node) {
		list_del_rcu(&r->node);
		call_rcu(&r->rcu, route_reclaim);
	}
	spin_unlock(&routes_lock);
	/* route_reclaim() is code of this module: wait until all have run */
	rcu_barrier();
}
