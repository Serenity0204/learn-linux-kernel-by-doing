/* SPDX-License-Identifier: GPL-2.0 */
/* The interface between the test side (core.c) and your code (tm.c). */
#ifndef TMLAB_H
#define TMLAB_H

#include <linux/types.h>

/* implemented in core.c */
void tm_fired(void);		/* a one-shot timer has expired */
bool tm_tick(u64 expiry);	/* one period; false: that was the last */
void tm_poll_once(void);	/* the slow poll: sleeps 200 ms */

/* implemented in tm.c */
void tm_setup(void);
void tm_timer_once(unsigned int ms);
void tm_hr_once(unsigned int ms);
void tm_timer_periodic(unsigned int ms);
void tm_hr_periodic(unsigned int ms);
void tm_poll_start(unsigned int ms);
void tm_teardown(void);

#endif
