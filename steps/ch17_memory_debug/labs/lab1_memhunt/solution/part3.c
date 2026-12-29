// SPDX-License-Identifier: GPL-2.0
#include <linux/errno.h>
#include <linux/slab.h>

#include "memhunt.h"

struct request {
	u32 id;
	char payload[48];
	u32 status;
	u64 done_ns;
};

/* The request the device is working on. Only one caller at a time. */
static struct request *pending;

noinline int req_submit(u32 id)
{
	struct request *r = kzalloc(sizeof(*r), GFP_KERNEL);

	if (!r)
		return -ENOMEM;
	r->id = id;
	pending = r;
	return 0;
}

noinline int req_cancel(void)
{
	if (!pending)
		return -ENOENT;
	kfree(pending);
	/* nobody may reach the freed request any more */
	pending = NULL;
	return 0;
}

/* The device has answered. */
noinline int req_complete(u32 status)
{
	struct request *r = pending;

	if (!r)
		return -ENOENT;
	r->status = status;
	r->done_ns = 1;
	pending = NULL;
	kfree(r);
	return 0;
}
