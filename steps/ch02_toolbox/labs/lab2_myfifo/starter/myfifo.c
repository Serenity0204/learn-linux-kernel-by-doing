// SPDX-License-Identifier: GPL-2.0
/*
 * Your fifo. One producer calls myfifo_in(), one consumer calls myfifo_out(),
 * myfifo_peek() and myfifo_skip(), with no lock between them.
 * Do not use the kernel's kfifo here. TODO(n) belongs to step n of README.md.
 */
#include <linux/errno.h>
#include <linux/log2.h>
#include <linux/minmax.h>
#include <linux/slab.h>

#include "myfifo.h"

int myfifo_init(struct myfifo *f, unsigned int size)
{
	/* TODO(1): round up to a power of two, at least 2; kmalloc; set every member */
	return -EOPNOTSUPP;
}

void myfifo_destroy(struct myfifo *f)
{
	kfree(f->buf);
	f->buf = NULL;
}

/* Bytes that can be taken out. */
unsigned int myfifo_len(const struct myfifo *f)
{
	/* TODO(1) */
	return 0;
}

/* Bytes that can still be put in. */
unsigned int myfifo_avail(const struct myfifo *f)
{
	/* TODO(1) */
	return 0;
}

/* Puts in as much of n bytes as fits, returns how much. */
unsigned int myfifo_in(struct myfifo *f, const void *src, unsigned int n)
{
	/*
	 * TODO(2): at most two copies, then advance f->in
	 * TODO(3): fifo_load_acquire(), fifo_memcpy(), fifo_store_release()
	 */
	return 0;
}

/* Takes out as much of n bytes as there is, returns how much. */
unsigned int myfifo_out(struct myfifo *f, void *dst, unsigned int n)
{
	/*
	 * TODO(2): at most two copies, then advance f->out
	 * TODO(3): the same three primitives
	 */
	return 0;
}

/* Like myfifo_out(), but the bytes stay in the fifo. */
unsigned int myfifo_peek(struct myfifo *f, void *dst, unsigned int n)
{
	/* TODO(4) */
	return 0;
}

/* Throws away up to n bytes, returns how many. */
unsigned int myfifo_skip(struct myfifo *f, unsigned int n)
{
	/* TODO(4) */
	return 0;
}
