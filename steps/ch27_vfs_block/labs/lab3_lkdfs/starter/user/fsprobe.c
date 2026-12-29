// SPDX-License-Identifier: GPL-2.0
/*
 * fsprobe DIR: the things a shell cannot check easily.
 * Holes read as zeros and mmap sees what write() wrote (step 3).
 *
 * fsprobe DIR unlink: an unlinked file stays usable while open (step 4).
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond, msg)						\
	do {								\
		if (!(cond)) {						\
			fprintf(stderr, "    fsprobe: %s\n", msg);	\
			return 1;					\
		}							\
	} while (0)

static int probe_unlink(const char *dir)
{
	char path[256], buf[8];
	struct stat st;
	int fd;

	snprintf(path, sizeof(path), "%s/doomed", dir);
	fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
	CHECK(fd >= 0 && write(fd, "from", 4) == 4, "cannot create a file");
	CHECK(unlink(path) == 0, "unlink failed");
	CHECK(stat(path, &st) != 0, "the name is still there after unlink");
	CHECK(fstat(fd, &st) == 0 && st.st_nlink == 0, "open file after unlink: links should be 0");
	CHECK(pread(fd, buf, 4, 0) == 4 && !memcmp(buf, "from", 4),
	      "open file after unlink: data is gone");
	close(fd);
	return 0;
}

int main(int argc, char **argv)
{
	char path[256], buf[8192];
	struct stat st;
	char *map;
	int fd, i;

	CHECK(argc >= 2, "usage: fsprobe DIR [unlink]");
	if (argc > 2)
		return probe_unlink(argv[1]);
	snprintf(path, sizeof(path), "%s/probe", argv[1]);

	fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0600);
	CHECK(fd >= 0, "cannot create a file");

	/* a write far behind the end leaves a hole */
	CHECK(pwrite(fd, "tail", 4, 100000) == 4, "pwrite at 100000 failed");
	CHECK(fstat(fd, &st) == 0 && st.st_size == 100004, "size after pwrite is not 100004");
	memset(buf, 'x', sizeof(buf));
	CHECK(pread(fd, buf, sizeof(buf), 4000) == sizeof(buf), "read in the hole failed");
	for (i = 0; i < (int)sizeof(buf); i++)
		CHECK(buf[i] == 0, "the hole does not read as zeros");

	CHECK(pwrite(fd, "across a page boundary", 22, 4090) == 22, "write across pages failed");
	CHECK(pread(fd, buf, 22, 4090) == 22 && !memcmp(buf, "across a page boundary", 22),
	      "data across two pages differs");

	map = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	CHECK(map != MAP_FAILED, "mmap failed");
	CHECK(!memcmp(map + 4090, "across", 6), "mmap does not see the written data");
	memcpy(map, "from mmap", 9);
	CHECK(pread(fd, buf, 9, 0) == 9 && !memcmp(buf, "from mmap", 9),
	      "read() does not see a store through mmap");
	munmap(map, 8192);

	CHECK(ftruncate(fd, 4) == 0, "ftruncate failed");
	CHECK(ftruncate(fd, 9) == 0, "ftruncate failed");
	CHECK(pread(fd, buf, 16, 0) == 9 && !memcmp(buf, "from\0\0\0\0\0", 9),
	      "cut and grown again: the old bytes came back");

	close(fd);
	return 0;
}
