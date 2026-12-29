// SPDX-License-Identifier: GPL-2.0
/* Events such as "link down" wait here until a program reads them. */
#include <linux/errno.h>

#include "mininic.h"

void ev_init(struct ev_fifo *f)
{
	spin_lock_init(&f->lock);
	f->head = 0;
	f->tail = 0;
}

/* The hard interrupt handler: the card reports an event. */
void ev_irq(struct ev_fifo *f, u32 ev)
{
	spin_lock(&f->lock);
	if (f->head - f->tail < EV_SIZE)
		f->ev[f->head++ % EV_SIZE] = ev;
	spin_unlock(&f->lock);
}

/*
 * read() on the event file: process context. A caller may already have
 * interrupts off. The card must be told while the fifo is still locked,
 * or its count and ours drift apart.
 */
int ev_read(struct ev_fifo *f, u32 *ev)
{
	int ret = -EAGAIN;

	spin_lock(&f->lock);
	if (f->head != f->tail) {
		*ev = f->ev[f->tail++ % EV_SIZE];
		hw_ack_event();
		ret = 0;
	}
	spin_unlock(&f->lock);
	return ret;
}
