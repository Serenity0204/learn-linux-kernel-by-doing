// SPDX-License-Identifier: GPL-2.0
/*
 * Read 4 KiB of a file that is not in the page cache, and record what the
 * kernel does. Only the second read() call below is between tracing on and off.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define TRACING "/sys/kernel/tracing/"

/*
 * run.sh lets the disk answer only 20 reads a second. Use up that allowance, so
 * that the read we trace has to wait for the disk, as it would for a real one.
 */
static void keep_disk_busy(void)
{
	int i, fd = open("/dev/mynvme0n1", O_RDONLY | O_DIRECT);
	void *page;

	/* O_DIRECT wants an aligned buffer */
	if (fd < 0 || posix_memalign(&page, 4096, 4096))
		exit(1);
	for (i = 0; i < 3; i++)
		if (pread(fd, page, 4096, 0) != 4096)
			perror("pread");
	free(page);
	close(fd);
}

static void put(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY);

	if (fd < 0 || write(fd, s, strlen(s)) < 0) {
		perror(path);
		exit(1);
	}
	close(fd);
}

int main(int argc, char **argv)
{
	int fd, on, cached = argc > 2;
	cpu_set_t cpu;
	char buf[4096];
	ssize_t n;

	CPU_ZERO(&cpu);
	CPU_SET(1, &cpu);
	if (sched_setaffinity(0, sizeof(cpu), &cpu)) {
		perror("sched_setaffinity");
		return 1;
	}
	fd = open(argv[1], O_RDONLY);
	if (fd < 0) {
		perror(argv[1]);
		return 1;
	}
	if (cached) {
		/* bring the page into the page cache first */
		if (pread(fd, buf, sizeof(buf), 0) != sizeof(buf))
			return 1;
	} else {
		/* the file is open: its inode stays, its pages go */
		put("/proc/sys/vm/drop_caches", "1");
		keep_disk_busy();
	}

	on = open(TRACING "tracing_on", O_WRONLY);
	if (on < 0 || write(on, "1", 1) != 1)
		return 1;
	n = read(fd, buf, sizeof(buf));
	if (write(on, "0", 1) != 1)
		return 1;

	printf("read() = %zd, first bytes: %.5s\n", n, buf);
	return n == sizeof(buf) ? 0 : 1;
}
