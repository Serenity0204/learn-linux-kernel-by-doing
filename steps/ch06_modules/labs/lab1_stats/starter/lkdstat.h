/* SPDX-License-Identifier: GPL-2.0 */
/* The interface between lkdstat.ko and the modules that use it. */
#ifndef LKDSTAT_H
#define LKDSTAT_H

#include <linux/module.h>

/* A source of numbers. The caller owns the structure until it unregisters. */
struct lkd_source {
	const char *name;
	int (*sample)(void);
	struct module *owner;		/* THIS_MODULE */
};

int lkd_source_register(const struct lkd_source *src);
void lkd_source_unregister(const struct lkd_source *src);

/* used inside lkdstat.ko only, not exported */
int lkd_table_show(char *buf);
int lkd_table_sample(const char *name);

#endif
