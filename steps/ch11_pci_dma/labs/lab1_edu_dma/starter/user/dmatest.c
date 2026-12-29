// SPDX-License-Identifier: GPL-2.0
/*
 * Tests /dev/edudma0.
 *   dmatest fill  OFFSET LEN SEED    pwrite a pattern into the card
 *   dmatest check OFFSET LEN SEED    pread it back and compare
 *   dmatest bounds                   requests at and beyond the end of the buffer
 *   dmatest rounds N                 two areas, N times, new patterns every time
 *   dmatest parallel                 four processes at once, 1 KiB each
 * The pattern depends on the seed and on the offset in the card's buffer.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define DEV	"/dev/edudma0"
#define SIZE	4096

static void pattern(unsigned char *p, int off, int len, int seed)
{
	for (int i = 0; i < len; i++)
		p[i] = seed + (off + i) * 13;
}

static int fill(int fd, int off, int len, int seed)
{
	unsigned char buf[SIZE];
	ssize_t n;

	pattern(buf, off, len, seed);
	n = pwrite(fd, buf, len, off);
	if (n == len)
		return 0;
	printf("    pwrite(%d bytes at %d): expected %d, got %zd %s\n",
	       len, off, len, n, n < 0 ? strerror(errno) : "");
	return 1;
}

static int check(int fd, int off, int len, int seed)
{
	unsigned char buf[SIZE], want[SIZE];
	ssize_t n;

	if (len < 0 || len > SIZE || off < 0)
		return 1;
	memset(buf, 0x5a, sizeof(buf));
	pattern(want, off, len, seed);
	n = pread(fd, buf, len, off);
	if (n != len) {
		printf("    pread(%d bytes at %d): expected %d, got %zd %s\n",
		       len, off, len, n, n < 0 ? strerror(errno) : "");
		return 1;
	}
	for (int i = 0; i < len; i++) {
		if (buf[i] == want[i])
			continue;
		printf("    wrong data at offset %d: expected 0x%02x, got 0x%02x\n",
		       off + i, want[i], buf[i]);
		return 1;
	}
	return 0;
}

/* want < 0 means: the call must fail with errno err */
static int expect(const char *what, ssize_t n, ssize_t want, int err)
{
	int e = errno;

	if (n == want && (n >= 0 || e == err))
		return 0;
	printf("    %s: expected %zd %s, got %zd %s\n", what,
	       want, want < 0 ? strerror(err) : "", n, n < 0 ? strerror(e) : "");
	return 1;
}

static int bounds(int fd)
{
	static unsigned char buf[2 * SIZE];

	/*
	 * First a request that starts inside the buffer and ends beyond it:
	 * it is short enough to be harmless in the kernel, so a driver that
	 * does not check the range always gets as far as the card.
	 */
	if (fill(fd, 0, 4000, 3))
		return 1;
	pattern(buf, 4000, 200, 4);
	if (expect("pwrite(200 at 4000)", pwrite(fd, buf, 200, 4000), 96, 0) ||
	    expect("pread(200 at 4000)", pread(fd, buf, 200, 4000), 96, 0) ||
	    check(fd, 4000, 96, 4) || check(fd, 0, 4000, 3))
		return 1;
	/* then one that is longer than the whole buffer */
	pattern(buf, 0, SIZE, 3);
	if (expect("pwrite(8192 at 0)", pwrite(fd, buf, 2 * SIZE, 0), SIZE, 0) ||
	    expect("pread(8192 at 0)", pread(fd, buf, 2 * SIZE, 0), SIZE, 0) ||
	    check(fd, 0, SIZE, 3))
		return 1;
	return expect("pwrite(10 at 4096)", pwrite(fd, buf, 10, SIZE), -1, ENOSPC) ||
	       expect("pwrite(10 at 100000)", pwrite(fd, buf, 10, 100000), -1, ENOSPC) ||
	       expect("pread(10 at 4096)", pread(fd, buf, 10, SIZE), 0, 0) ||
	       expect("pread(10 at 100000)", pread(fd, buf, 10, 100000), 0, 0) ||
	       expect("pwrite(0 bytes at 0)", pwrite(fd, buf, 0, 0), 0, 0) ||
	       expect("pread(0 bytes at 0)", pread(fd, buf, 0, 0), 0, 0) ||
	       check(fd, 0, 4000, 3);
}

static int rounds(int fd, int n)
{
	for (int r = 0; r < n; r++) {
		/* write both areas first: the last write is not the next read */
		if (fill(fd, 0, 1024, 2 * r + 1) ||
		    fill(fd, 2048, 1024, 2 * r + 2) ||
		    check(fd, 0, 1024, 2 * r + 1) ||
		    check(fd, 2048, 1024, 2 * r + 2)) {
			printf("    (round %d of %d)\n", r + 1, n);
			return 1;
		}
	}
	return 0;
}

static int parallel(int fd)
{
	int start[2], bad = 0, status;
	char c;

	if (pipe(start))
		return 1;
	for (int i = 0; i < 4; i++) {
		if (fork() == 0) {
			close(start[1]);
			if (read(start[0], &c, 1) < 0)	/* EOF: go */
				_exit(1);
			for (int r = 0; r < 4; r++) {
				int seed = 40 * i + r + 50;

				if (fill(fd, 1024 * i, 1024, seed) ||
				    check(fd, 1024 * i, 1024, seed)) {
					printf("    (process %d of 4)\n", i + 1);
					_exit(1);
				}
			}
			_exit(0);
		}
	}
	close(start[1]);
	while (wait(&status) > 0)
		bad |= status != 0;
	for (int i = 0; i < 4 && !bad; i++)
		bad = check(fd, 1024 * i, 1024, 40 * i + 3 + 50);
	return bad;
}

int main(int argc, char **argv)
{
	int fd;

	setvbuf(stdout, NULL, _IOLBF, 0);
	fd = open(DEV, O_RDWR);
	if (fd < 0) {
		printf("    open %s: %s\n", DEV, strerror(errno));
		return 1;
	}
	if (argc == 5 && !strcmp(argv[1], "fill"))
		return fill(fd, atoi(argv[2]), atoi(argv[3]), atoi(argv[4]));
	if (argc == 5 && !strcmp(argv[1], "check"))
		return check(fd, atoi(argv[2]), atoi(argv[3]), atoi(argv[4]));
	if (argc == 2 && !strcmp(argv[1], "bounds"))
		return bounds(fd);
	if (argc == 3 && !strcmp(argv[1], "rounds"))
		return rounds(fd, atoi(argv[2]));
	if (argc == 2 && !strcmp(argv[1], "parallel"))
		return parallel(fd);
	printf("usage: dmatest fill|check OFFSET LEN SEED | bounds | rounds N | parallel\n");
	return 2;
}
