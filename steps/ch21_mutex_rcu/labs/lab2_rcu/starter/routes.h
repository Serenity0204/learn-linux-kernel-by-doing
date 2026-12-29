/* SPDX-License-Identifier: GPL-2.0 */
/* A small routing table: many look routes up, few change them. */
#ifndef ROUTES_H
#define ROUTES_H

#include "keeper.h"

int route_add(int key, int hop);		/* 0 or -ENOMEM */
int route_lookup(int key, int *hop);		/* 0 or -ENOENT */
int route_update(int key, int hop);		/* 0, -ENOENT or -ENOMEM */
int route_del(int key);				/* 0 or -ENOENT */
void routes_exit(void);				/* empties the table */

#endif
