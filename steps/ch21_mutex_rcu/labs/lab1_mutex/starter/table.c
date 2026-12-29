// SPDX-License-Identifier: GPL-2.0
/* A table that many read and few write. Protect it with its rw_semaphore. */
#include "mymutex.h"

void table_init(struct cfg_table *t)
{
	init_rwsem(&t->sem);
	t->a = 0;
	t->b = 0;
}

void table_read(struct cfg_table *t, cfg_visit_t visit, void *arg)
{
	/* TODO(5): lock for reading around the visit */
	visit(t->a, t->b, arg);
}

void table_update(struct cfg_table *t, int v, cfg_pause_t pause, void *arg)
{
	/* TODO(5): lock for writing around the update */
	t->a = v;
	pause(arg);
	t->b = v;
}
