// SPDX-License-Identifier: GPL-2.0
#include <linux/slab.h>

#include "memhunt.h"

struct channel {
	u32 id;
	u32 rate;
	u32 errors;
	char name[88];
};

static noinline void channel_count_error(struct channel *c)
{
	c->errors++;
}

noinline u32 channel_first_error(void)
{
	struct channel *c = kmalloc(sizeof(*c), GFP_KERNEL);
	u32 errors;

	if (!c)
		return 0;
	c->id = 1;
	c->rate = 9600;
	channel_count_error(c);
	errors = c->errors;
	kfree(c);
	return errors;
}
