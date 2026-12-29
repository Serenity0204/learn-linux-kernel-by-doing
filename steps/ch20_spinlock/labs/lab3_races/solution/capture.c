// SPDX-License-Identifier: GPL-2.0
/* Packet capture: a buffer that the card fills while capture is on. */
#include <linux/errno.h>
#include <linux/ktime.h>

#include "mininic.h"

#define PERIOD (NSEC_PER_MSEC)

/* The hard interrupt handler: the card has one more sample. */
static enum hrtimer_restart capture_irq(struct hrtimer *t)
{
	struct capture *c = container_of(t, struct capture, timer);

	hw_sample(&c->buf[c->pos++ % CAP_SLOTS]);
	hrtimer_forward_now(t, ns_to_ktime(PERIOD));
	return HRTIMER_RESTART;
}

/* ioctl: process context. */
int capture_start(struct capture *c)
{
	c->buf = hw_alloc(CAP_SLOTS * sizeof(*c->buf));
	if (!c->buf)
		return -ENOMEM;
	c->pos = 0;
	hrtimer_setup(&c->timer, capture_irq, CLOCK_MONOTONIC,
		      HRTIMER_MODE_REL_HARD);
	hrtimer_start(&c->timer, ns_to_ktime(PERIOD), HRTIMER_MODE_REL_HARD);
	return 0;
}

/* ioctl: process context, on any CPU. Frees the buffer. */
void capture_stop(struct capture *c)
{
	/*
	 * First stop the user of the buffer: when hrtimer_cancel() returns,
	 * the handler is not running on any CPU and will not run again.
	 */
	hrtimer_cancel(&c->timer);
	hw_free(c->buf);
	c->buf = NULL;
}
