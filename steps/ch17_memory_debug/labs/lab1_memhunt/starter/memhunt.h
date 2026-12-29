/* SPDX-License-Identifier: GPL-2.0 */
/* What harness.c calls. You do not need to change this file. */
#ifndef MEMHUNT_H
#define MEMHUNT_H

#include <linux/types.h>

/* 1: the label of a sensor. The caller kfree()s it. */
char *label_dup(const char *name);

/* 2: the sum of the first n samples */
u32 samples_sum(const u32 *samples, int n);

/* 3: one request that is waiting for its device */
struct request;
int req_submit(u32 id);
int req_cancel(void);
int req_complete(u32 status);

/* 4: a buffer for one transfer; returns 0 or a negative error */
int xfer_run(size_t len);

/* 5: parse "1,2,3" and return the sum of the numbers, at most four */
int limits_sum(const char *text);

/* 6: the error counter of a new channel */
u32 channel_first_error(void);

#endif
