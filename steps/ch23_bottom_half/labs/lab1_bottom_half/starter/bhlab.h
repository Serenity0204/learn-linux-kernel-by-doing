/* SPDX-License-Identifier: GPL-2.0 */
/* The interface between the fake device (fakedev.c) and your code (bh.c). */
#ifndef BHLAB_H
#define BHLAB_H

#include <linux/types.h>

#define BH_CHANNELS	4
#define BH_ANY		(-1)

/* implemented in fakedev.c */
bool bh_pop(int channel, u32 *seq);	/* next item of a channel, or of any */
void bh_record(u32 seq);		/* "processed", notes the context */
void bh_store(u32 seq);			/* slow: takes a mutex and sleeps */
void bh_beat(void);			/* one heartbeat: sleeps 5 ms */
void fake_irq_stop(void);		/* no more interrupts after this */

/* implemented in bh.c */
int bh_setup(int mode);
void bh_irq(u32 seq);			/* called in hard interrupt context */
void bh_teardown(void);

#endif
