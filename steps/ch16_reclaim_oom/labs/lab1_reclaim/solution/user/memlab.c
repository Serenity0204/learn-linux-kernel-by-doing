// SPDX-License-Identifier: GPL-2.0
/*
 * memlab: put memory under pressure and look at what the kernel did with it.
 *   memlab swap    anonymous memory larger than the cgroup limit
 *   memlab pick    which pages are reclaimed first
 *   memlab refault a file that does not fit, read again and again
 *   memlab hog MB  touch MB of anonymous memory (for global pressure)
 * Except for hog, it has to run inside a cgroup; test.sh does that.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define MIB (1024UL * 1024)
#define PAGE 4096UL
#define DISK "/dev/vda"

static void die(const char *what)
{
	perror(what);
	exit(1);
}

/* How many pages of [p, p + len) are in swap right now? */
static size_t count_swapped(const char *p, size_t len)
{
	int fd = open("/proc/self/pagemap", O_RDONLY);
	size_t i, n = 0;
	unsigned long long entry;

	if (fd < 0)
		die("pagemap");
	for (i = 0; i < len / PAGE; i++) {
		off_t off = ((uintptr_t)p / PAGE + i) * sizeof(entry);

		if (pread(fd, &entry, sizeof(entry), off) != sizeof(entry))
			die("read pagemap");
		n += (entry >> 62) & 1;		/* bit 62: swapped */
	}
	close(fd);
	return n;
}

/* How many pages of the file mapping [p, p + len) are in the page cache? */
static size_t count_resident(char *p, size_t len)
{
	unsigned char *vec = malloc(len / PAGE);
	size_t i, n = 0;

	if (!vec || mincore(p, len, vec))
		die("mincore");
	for (i = 0; i < len / PAGE; i++)
		n += vec[i] & 1;
	free(vec);
	return n;
}

/* Ask the kernel to reclaim from this cgroup: write cmd to memory.reclaim. */
static void reclaim(const char *cgroup, const char *cmd)
{
	char path[256];
	int fd;

	snprintf(path, sizeof(path), "%s/memory.reclaim", cgroup);
	fd = open(path, O_WRONLY);
	if (fd < 0)
		die(path);
	/* EAGAIN only says that less than asked for was reclaimed */
	if (write(fd, cmd, strlen(cmd)) < 0)
		perror("memory.reclaim");
	close(fd);
}

/* The value of one line of memory.stat. */
static long stat_value(const char *cgroup, const char *key)
{
	char path[256], name[64];
	long value;
	FILE *f;

	snprintf(path, sizeof(path), "%s/memory.stat", cgroup);
	f = fopen(path, "r");
	if (!f)
		die(path);
	while (fscanf(f, "%63s %ld", name, &value) == 2) {
		if (!strcmp(name, key)) {
			fclose(f);
			return value;
		}
	}
	fclose(f);
	fprintf(stderr, "no %s in %s\n", key, path);
	exit(1);
}

static char *anon_map(size_t len)
{
	char *p = mmap(NULL, len, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	if (p == MAP_FAILED)
		die("mmap");
	return p;
}

/* Give every page its own content, so that we can check it later. */
static void fill(char *p, size_t len)
{
	size_t i;

	for (i = 0; i < len; i += PAGE)
		*(long *)(p + i) = i + 1;
}

static size_t wrong_pages(const char *p, size_t len)
{
	size_t i, bad = 0;

	for (i = 0; i < len; i += PAGE)
		bad += *(const long *)(p + i) != (long)(i + 1);
	return bad;
}

static void read_file(int fd, size_t off, size_t len)
{
	char buf[PAGE];
	size_t i;

	for (i = off; i < off + len; i += PAGE)
		if (pread(fd, buf, PAGE, i) != PAGE)
			die("read " DISK);
}

static int cmd_swap(void)
{
	size_t len = 64 * MIB;
	char *p = anon_map(len);

	fill(p, len);
	printf("pages %zu\n", len / PAGE);
	printf("swapped_after_fill %zu\n", count_swapped(p, len));
	printf("wrong %zu\n", wrong_pages(p, len));
	printf("swapped_after_read %zu\n", count_swapped(p, len));
	return 0;
}

/*
 * 16 MiB of file pages (the first 4 MiB read often: "hot") and 16 MiB of
 * anonymous pages.  First ask for 8 MiB of file pages only, then for 8 MiB of
 * anonymous pages only.
 */
static int cmd_pick(const char *cgroup)
{
	size_t len = 16 * MIB, hot = 4 * MIB;
	int fd = open(DISK, O_RDONLY), i;
	char *anon, *file;

	if (fd < 0)
		die(DISK);
	read_file(fd, 0, len);
	for (i = 0; i < 3; i++)
		read_file(fd, 0, hot);
	anon = anon_map(len);
	fill(anon, len);
	/* mapped only to ask mincore(); never touched through this mapping */
	file = mmap(NULL, len, PROT_READ, MAP_SHARED, fd, 0);
	if (file == MAP_FAILED)
		die("mmap " DISK);

	printf("before hot %zu cold %zu swapped %zu\n",
	       count_resident(file, hot), count_resident(file + hot, len - hot),
	       count_swapped(anon, len));
	reclaim(cgroup, "8M swappiness=0");
	printf("file_only hot %zu cold %zu swapped %zu\n",
	       count_resident(file, hot), count_resident(file + hot, len - hot),
	       count_swapped(anon, len));
	reclaim(cgroup, "8M swappiness=max");
	printf("anon_only hot %zu cold %zu swapped %zu\n",
	       count_resident(file, hot), count_resident(file + hot, len - hot),
	       count_swapped(anon, len));
	return 0;
}

/*
 * Read the same 20 MiB three times and count how often pages come back.
 * It is the second half of the disk, which the other commands never read.
 */
static int cmd_refault(const char *cgroup)
{
	int fd = open(DISK, O_RDONLY), pass;
	long before;

	if (fd < 0)
		die(DISK);
	/* no readahead: count only what read_file() asks for */
	posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM);
	for (pass = 1; pass <= 3; pass++) {
		before = stat_value(cgroup, "workingset_refault_file");
		read_file(fd, 32 * MIB, 20 * MIB);
		printf("pass %d refault %ld\n", pass,
		       stat_value(cgroup, "workingset_refault_file") - before);
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *cgroup = getenv("CG");

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc == 3 && !strcmp(argv[1], "hog")) {
		size_t len = strtoul(argv[2], NULL, 0) * MIB;

		fill(anon_map(len), len);
		return 0;
	}
	if (argc == 2 && cgroup) {
		if (!strcmp(argv[1], "swap"))
			return cmd_swap();
		if (!strcmp(argv[1], "pick"))
			return cmd_pick(cgroup);
		if (!strcmp(argv[1], "refault"))
			return cmd_refault(cgroup);
	}
	fprintf(stderr, "usage: CG=/sys/fs/cgroup/x memlab swap|pick|refault\n"
		"       memlab hog MB\n");
	return 2;
}
