/* SPDX-License-Identifier: GPL-2.0 */
/*
 * One route that everybody reads and somebody replaces from time to time.
 * Each partN.c has its own read and update; one of them has one mistake.
 */
#ifndef HUNT_H
#define HUNT_H

#include <linux/slab.h>
#include <linux/spinlock.h>

#include "keeper.h"

extern struct route __rcu *hunt_route;
extern spinlock_t hunt_lock;		/* for the writers */

/* Fills in r->hop from the device. It takes a while. */
void hunt_load(struct route *r, int hop);

int part1_read(void);
void part1_update(int hop);
int part2_read(void);
void part2_update(int hop);
int part3_read(void);
void part3_update(int hop);
int part4_read(void);
void part4_update(int hop);
int part5_read(void);
void part5_update(int hop);

#endif
