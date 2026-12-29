/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by harness.c and the parts. You do not need to change this file. */
#ifndef LAB_H
#define LAB_H

#include <linux/mutex.h>
#include <linux/types.h>

/* Each part has a run function (0 = it did its work) and a cleanup. */
int part1_run(void);
void part1_exit(void);
int part2_run(void);
void part2_exit(void);
int part3_run(void);
void part3_exit(void);
int part4_run(bool together);
void part4_exit(void);
int part5_run(void);
void part5_exit(void);
int part6_run(bool contended);
void part6_exit(void);

/*
 * Part 4 calls this right after it has taken its first lock. The harness
 * uses it to let two threads each hold one lock at the same moment.
 */
void between_locks(void);

/* Part 6: the lock that protects the configuration. */
extern struct mutex config_lock;

#endif
