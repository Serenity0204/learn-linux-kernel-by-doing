// SPDX-License-Identifier: GPL-2.0
/*
 * blk: reads and writes a block device with O_DIRECT, so that every call
 * really reaches the driver and not the page cache.
 *
 *	blk write DEV OFFSET_KIB LEN_KIB SEED	fill with a pattern
 *	blk check DEV OFFSET_KIB LEN_KIB SEED	read back and compare
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	unsigned char *buf, *want;
	size_t len, i;
	off_t off;
	ssize_t n;
	int fd, wr;
	unsigned int seed;

	if (argc != 6) {
		fprintf(stderr, "usage: blk write|check DEV OFF_KIB LEN_KIB SEED\n");
		return 2;
	}
	wr = !strcmp(argv[1], "write");
	off = atoll(argv[3]) * 1024;
	len = atoll(argv[4]) * 1024;
	seed = atoi(argv[5]);

	if (posix_memalign((void **)&buf, 4096, len) ||
	    posix_memalign((void **)&want, 4096, len)) {
		fprintf(stderr, "out of memory\n");
		return 1;
	}
	/* the pattern depends on the position, so misplaced blocks show up */
	for (i = 0; i < len; i++)
		want[i] = (off + i) / 512 * 31 + i % 251 + seed;

	fd = open(argv[2], (wr ? O_WRONLY : O_RDONLY) | O_DIRECT);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", argv[2], strerror(errno));
		return 1;
	}
	n = wr ? pwrite(fd, want, len, off) : pread(fd, buf, len, off);
	if (n != (ssize_t)len) {
		fprintf(stderr, "%s %s: %s\n", argv[1], argv[2],
			n < 0 ? strerror(errno) : "short transfer");
		return 1;
	}
	if (!wr) {
		for (i = 0; i < len; i++) {
			if (buf[i] != want[i]) {
				fprintf(stderr, "%s: wrong data at byte %lld\n",
					argv[2], (long long)(off + i));
				return 1;
			}
		}
	}
	close(fd);
	return 0;
}
