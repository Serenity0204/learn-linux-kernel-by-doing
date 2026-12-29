/* SPDX-License-Identifier: GPL-2.0 */
/* Given: the layout of your fifo and the primitives the harness can watch. */
#ifndef MYFIFO_H
#define MYFIFO_H

#include <linux/string.h>
#include <linux/types.h>
#include <asm/barrier.h>

struct myfifo {
	u8 *buf;
	unsigned int size;	/* a power of two */
	unsigned int mask;	/* size - 1 */
	unsigned int in;	/* bytes ever put in, only the producer writes it */
	unsigned int out;	/* bytes ever taken out, only the consumer writes it */
};

/*
 * The same as smp_load_acquire(), smp_store_release() and memcpy(), but the
 * harness records the order in which you use them. 'p' is a pointer.
 */
void trace_op(char op, const void *addr);

#define fifo_load_acquire(p)					\
({								\
	typeof(p) _from = (p);					\
								\
	trace_op('A', _from);					\
	/* pairs with the other side's release */		\
	smp_load_acquire(_from);				\
})
#define fifo_store_release(p, v)				\
do {								\
	typeof(p) _to = (p);					\
								\
	trace_op('R', _to);					\
	/* pairs with the other side's acquire */		\
	smp_store_release(_to, v);				\
} while (0)
#define fifo_memcpy(dst, src, n)	({ trace_op('C', NULL); memcpy(dst, src, n); })

/* myfifo.c: your code. One producer calls in, one consumer calls the rest. */
int myfifo_init(struct myfifo *f, unsigned int size);
void myfifo_destroy(struct myfifo *f);
unsigned int myfifo_len(const struct myfifo *f);
unsigned int myfifo_avail(const struct myfifo *f);
unsigned int myfifo_in(struct myfifo *f, const void *src, unsigned int n);
unsigned int myfifo_out(struct myfifo *f, void *dst, unsigned int n);
unsigned int myfifo_peek(struct myfifo *f, void *dst, unsigned int n);
unsigned int myfifo_skip(struct myfifo *f, unsigned int n);

#endif
