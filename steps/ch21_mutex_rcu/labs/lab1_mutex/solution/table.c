// SPDX-License-Identifier: GPL-2.0
/* A table that many read and few write. */
#include "mymutex.h"

void table_init(struct cfg_table *t)
{
	init_rwsem(&t->sem);
	t->a = 0;
	t->b = 0;
}

void table_read(struct cfg_table *t, cfg_visit_t visit, void *arg)
{
	down_read(&t->sem);
	visit(t->a, t->b, arg);
	up_read(&t->sem);
}

void table_update(struct cfg_table *t, int v, cfg_pause_t pause, void *arg)
{
	down_write(&t->sem);
	t->a = v;
	pause(arg);
	t->b = v;
	up_write(&t->sem);
}
