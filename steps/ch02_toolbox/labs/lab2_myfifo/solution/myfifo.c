// SPDX-License-Identifier: GPL-2.0
/* Reference solution: a single producer, single consumer byte fifo. */
#include <linux/errno.h>
#include <linux/log2.h>
#include <linux/minmax.h>
#include <linux/slab.h>

#include "myfifo.h"

int myfifo_init(struct myfifo *f, unsigned int size)
{
	f->buf = NULL;
	f->in = 0;
	f->out = 0;
	if (size < 2 || size > 1U << 30)
		return -EINVAL;
	f->size = roundup_pow_of_two(size);
	f->mask = f->size - 1;
	f->buf = kmalloc(f->size, GFP_KERNEL);
	return f->buf ? 0 : -ENOMEM;
}

void myfifo_destroy(struct myfifo *f)
{
	kfree(f->buf);
	f->buf = NULL;
}

/* Unsigned subtraction stays right when the indices wrap around 2^32. */
unsigned int myfifo_len(const struct myfifo *f)
{
	return READ_ONCE(f->in) - READ_ONCE(f->out);
}

unsigned int myfifo_avail(const struct myfifo *f)
{
	return f->size - myfifo_len(f);
}

unsigned int myfifo_in(struct myfifo *f, const void *src, unsigned int n)
{
	unsigned int in = f->in;	/* ours: nobody else writes it */
	/* acquire: the consumer is done reading the space it gave back */
	unsigned int out = fifo_load_acquire(&f->out);
	unsigned int off = in & f->mask;
	unsigned int first;

	n = min(n, f->size - (in - out));
	first = min(n, f->size - off);
	fifo_memcpy(f->buf + off, src, first);
	fifo_memcpy(f->buf, src + first, n - first);
	/* release: the data is visible before the new index is */
	fifo_store_release(&f->in, in + n);
	return n;
}

/* The copy that peek and out share: n is already known to be there. */
static void copy_out(struct myfifo *f, void *dst, unsigned int n, unsigned int out)
{
	unsigned int off = out & f->mask;
	unsigned int first = min(n, f->size - off);

	fifo_memcpy(dst, f->buf + off, first);
	fifo_memcpy(dst + first, f->buf, n - first);
}

unsigned int myfifo_peek(struct myfifo *f, void *dst, unsigned int n)
{
	/* acquire: pairs with the release in myfifo_in() */
	unsigned int in = fifo_load_acquire(&f->in);

	n = min(n, in - f->out);
	copy_out(f, dst, n, f->out);
	return n;
}

unsigned int myfifo_out(struct myfifo *f, void *dst, unsigned int n)
{
	n = myfifo_peek(f, dst, n);
	/* release: we have finished reading before the producer may reuse it */
	fifo_store_release(&f->out, f->out + n);
	return n;
}

unsigned int myfifo_skip(struct myfifo *f, unsigned int n)
{
	n = min(n, myfifo_len(f));
	fifo_store_release(&f->out, f->out + n);
	return n;
}
