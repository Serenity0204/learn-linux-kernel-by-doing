/* SPDX-License-Identifier: GPL-2.0 */
/*
 * mininic: four pieces of a network card driver.
 * You may change the structures and the four driver files.
 * harness.c is the test bench and the fake hardware: leave it alone.
 */
#ifndef MININIC_H
#define MININIC_H

#include <linux/atomic.h>
#include <linux/hrtimer.h>
#include <linux/spinlock.h>
#include <linux/types.h>

/* tx.c: the send ring has a limited number of free slots */
struct tx_ring {
	atomic_t free;
};

void tx_init(struct tx_ring *tx, int slots);
int tx_free_slots(struct tx_ring *tx);
int tx_send(struct tx_ring *tx);
void tx_complete(struct tx_ring *tx);

/* stats.c: how much has arrived */
struct rx_stats {
	atomic64_t packets;
	atomic64_t bytes;
};

void rx_init(struct rx_stats *s);
void rx_account(struct rx_stats *s);
u64 rx_packets(struct rx_stats *s);
u64 rx_bytes(struct rx_stats *s);

/* events.c: link and error events, from the interrupt to the reader */
#define EV_SIZE 16

struct ev_fifo {
	spinlock_t lock;	/* protects head, tail and ev[] */
	unsigned int head, tail;
	u32 ev[EV_SIZE];
};

void ev_init(struct ev_fifo *f);
void ev_irq(struct ev_fifo *f, u32 ev);
int ev_read(struct ev_fifo *f, u32 *ev);

/* capture.c: the card samples into a buffer while capture is on */
#define CAP_SLOTS 64

struct capture {
	struct hrtimer timer;
	u32 *buf;
	unsigned int pos;
};

int capture_start(struct capture *c);
void capture_stop(struct capture *c);

/* The fake hardware (harness.c). Each call takes a while, like a real bus. */
void hw_write_desc(void);		/* put one packet into the send ring */
u32 hw_read_len(void);			/* length of the packet just received */
void hw_ack_event(void);		/* tell the card one event was taken */
void hw_sample(u32 *slot);		/* the card writes one sample */
void *hw_alloc(size_t size);		/* memory the card can write to */
void hw_free(void *p);

#endif
