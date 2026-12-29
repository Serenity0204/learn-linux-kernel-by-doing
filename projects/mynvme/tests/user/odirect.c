// SPDX-License-Identifier: GPL-2.0
/*
 * One O_DIRECT read or write whose buffer starts "offset" bytes into a page,
 * which dd cannot do:
 *   odirect read|write|dsync <device> <lba> <blocks> <offset> <file>
 * Blocks are 512 bytes. "write" takes the data from <file>, "read" puts it
 * there. "dsync" is a write with O_DSYNC: on the disk when it returns.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void die(const char *what)
{
	perror(what);
	exit(1);
}

int main(int argc, char **argv)
{
	unsigned long long lba;
	size_t len, offset;
	char *mem, *buf;
	int dev, file, wr, flags;

	if (argc != 7) {
		fprintf(stderr, "usage: see the top of odirect.c\n");
		return 2;
	}
	flags = !strcmp(argv[1], "dsync") ? O_DSYNC : 0;
	wr = flags || !strcmp(argv[1], "write");
	lba = strtoull(argv[3], NULL, 0);
	len = strtoul(argv[4], NULL, 0) * 512;
	offset = strtoul(argv[5], NULL, 0);

	if (posix_memalign((void **)&mem, 4096, len + 4096))
		die("posix_memalign");
	/* what a read does not overwrite stays recognizable */
	memset(mem, 0xee, len + 4096);
	buf = mem + offset;

	file = open(argv[6], wr ? O_RDONLY : O_WRONLY | O_CREAT | O_TRUNC,
		    0644);
	if (file < 0)
		die(argv[6]);
	dev = open(argv[2], (wr ? O_WRONLY : O_RDONLY) | O_DIRECT | flags);
	if (dev < 0)
		die(argv[2]);

	if (wr) {
		if (read(file, buf, len) != (ssize_t)len)
			die("read file");
		if (pwrite(dev, buf, len, lba * 512) != (ssize_t)len)
			die("pwrite");
	} else {
		if (pread(dev, buf, len, lba * 512) != (ssize_t)len)
			die("pread");
		if (write(file, buf, len) != (ssize_t)len)
			die("write file");
	}
	return 0;
}
