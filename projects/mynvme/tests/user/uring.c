// SPDX-License-Identifier: GPL-2.0
/*
 * uring <device> <first 4 KiB block> <count>: reads with io_uring in IOPOLL
 * mode, one block at a time, and writes the data to standard output. Polled
 * reads go to the queues without interrupts. Raw system calls, no liburing.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/io_uring.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define BS 4096

static void die(const char *what, int err)
{
	fprintf(stderr, "uring: %s: %s\n", what, strerror(err));
	exit(1);
}

int main(int argc, char **argv)
{
	struct io_uring_params p = { .flags = IORING_SETUP_IOPOLL };
	struct io_uring_sqe *sqes;
	struct io_uring_cqe *cqes;
	unsigned int *sq_tail, *sq_array, *cq_head, *cq_tail, *cq_mask, i;
	char *sq, *cq, *buf;
	long first, count, n;
	int ring, fd;

	if (argc != 4)
		die("usage: uring <device> <first block> <count>", EINVAL);
	first = atol(argv[2]);
	count = atol(argv[3]);

	fd = open(argv[1], O_RDONLY | O_DIRECT);
	if (fd < 0)
		die("open", errno);
	ring = syscall(__NR_io_uring_setup, 1, &p);
	if (ring < 0)
		die("io_uring_setup", errno);
	sq = mmap(NULL, p.sq_off.array + p.sq_entries * sizeof(unsigned int),
		  PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_SQ_RING);
	cq = mmap(NULL, p.cq_off.cqes + p.cq_entries * sizeof(*cqes),
		  PROT_READ | PROT_WRITE, MAP_SHARED, ring, IORING_OFF_CQ_RING);
	sqes = mmap(NULL, p.sq_entries * sizeof(*sqes), PROT_READ | PROT_WRITE,
		    MAP_SHARED, ring, IORING_OFF_SQES);
	if (sq == MAP_FAILED || cq == MAP_FAILED || sqes == MAP_FAILED)
		die("mmap", errno);
	sq_tail = (unsigned int *)(sq + p.sq_off.tail);
	sq_array = (unsigned int *)(sq + p.sq_off.array);
	cq_head = (unsigned int *)(cq + p.cq_off.head);
	cq_tail = (unsigned int *)(cq + p.cq_off.tail);
	cq_mask = (unsigned int *)(cq + p.cq_off.ring_mask);
	cqes = (struct io_uring_cqe *)(cq + p.cq_off.cqes);
	if (posix_memalign((void **)&buf, BS, BS))
		die("posix_memalign", ENOMEM);

	for (n = 0; n < count; n++) {
		i = *sq_tail & (p.sq_entries - 1);
		memset(&sqes[i], 0, sizeof(sqes[i]));
		sqes[i].opcode = IORING_OP_READ;
		sqes[i].fd = fd;
		sqes[i].addr = (unsigned long)buf;
		sqes[i].len = BS;
		sqes[i].off = (first + n) * BS;
		sq_array[i] = i;
		__atomic_store_n(sq_tail, *sq_tail + 1, __ATOMIC_RELEASE);
		/* with IOPOLL, waiting means polling inside the kernel */
		if (syscall(__NR_io_uring_enter, ring, 1, 1,
			    IORING_ENTER_GETEVENTS, NULL, 0) < 0)
			die("io_uring_enter", errno);
		while (__atomic_load_n(cq_tail, __ATOMIC_ACQUIRE) == *cq_head)
			if (syscall(__NR_io_uring_enter, ring, 0, 1,
				    IORING_ENTER_GETEVENTS, NULL, 0) < 0)
				die("io_uring_enter", errno);
		i = *cq_head & *cq_mask;
		if (cqes[i].res != BS)
			die("polled read", cqes[i].res < 0 ? -cqes[i].res : EIO);
		__atomic_store_n(cq_head, *cq_head + 1, __ATOMIC_RELEASE);
		if (write(1, buf, BS) != BS)
			die("write", errno);
	}
	return 0;
}
