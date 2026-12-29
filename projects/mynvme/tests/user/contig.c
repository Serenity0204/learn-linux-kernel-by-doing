// SPDX-License-Identifier: GPL-2.0
/*
 * contig <device> <lba>: one 256 KiB O_DIRECT write and read back whose buffer
 * is physically contiguous and starts 2048 bytes into a page. The block layer
 * then builds a single 256 KiB segment, which is more than a bounce buffer
 * (swiotlb=force) can map at once. Needs root, for /proc/self/pagemap.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE	4096
#define LEN	(256 * 1024)
#define NPAGES	(LEN / PAGE + 1)	/* the offset spills into one more */
#define POOL	16384			/* 64 MiB to search in */

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static unsigned long long frame_of(int pagemap, const char *addr)
{
	unsigned long long entry;

	if (pread(pagemap, &entry, sizeof(entry),
		  (uintptr_t)addr / PAGE * sizeof(entry)) != sizeof(entry))
		die("pagemap");
	return entry & ((1ULL << 55) - 1);
}

int main(int argc, char **argv)
{
	unsigned long long frame, prev = 0;
	char *pool, *buf, *copy;
	int pagemap, dev, run = 0;
	unsigned long long pos;
	long i;

	if (argc != 3) {
		fprintf(stderr, "usage: contig <device> <lba>\n");
		return 2;
	}
	pos = strtoull(argv[2], NULL, 0) * 512;
	pool = mmap(NULL, (size_t)POOL * PAGE, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS | MAP_POPULATE, -1, 0);
	pagemap = open("/proc/self/pagemap", O_RDONLY);
	if (pool == MAP_FAILED || pagemap < 0)
		die("setup");

	/* NPAGES pages in a row, virtually and physically */
	for (i = 0; i < POOL && run < NPAGES; i++) {
		frame = frame_of(pagemap, pool + i * PAGE);
		run = run && frame == prev + 1 ? run + 1 : 1;
		prev = frame;
	}
	if (run < NPAGES) {
		fprintf(stderr, "contig: no %d contiguous pages found\n", NPAGES);
		return 3;
	}
	buf = pool + (i - NPAGES) * PAGE + 2048;

	copy = malloc(LEN);
	dev = open(argv[1], O_RDWR | O_DIRECT);
	if (!copy || dev < 0)
		die(argv[1]);
	for (i = 0; i < LEN; i++)
		buf[i] = i * 31 + (i >> 12);
	memcpy(copy, buf, LEN);
	if (pwrite(dev, buf, LEN, pos) != LEN)
		die("contig: write");
	memset(buf, 0, LEN);
	if (pread(dev, buf, LEN, pos) != LEN)
		die("contig: read");
	if (memcmp(buf, copy, LEN)) {
		fprintf(stderr, "contig: the data read back differs\n");
		return 1;
	}
	puts("contig: 256 KiB written and read back");
	return 0;
}
