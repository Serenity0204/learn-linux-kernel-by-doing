// SPDX-License-Identifier: GPL-2.0
/* Lab 15/1: count page faults and watch page frame numbers change. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/types.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define PAGE 4096UL
#define ANON_PAGES 256
#define ZERO_PAGES 64
#define FILE_PAGES 64

struct faults {
	long min, maj;
};

static void die(const char *what)
{
	perror(what);
	exit(1);
}

/* An anonymous private mapping: nothing behind it until it is touched. */
static char *map_anon(int pages)
{
	char *p = mmap(NULL, pages * PAGE, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	if (p == MAP_FAILED)
		die("mmap");
	return p;
}

static void read_pages(volatile char *p, int pages)
{
	for (int i = 0; i < pages; i++)
		(void)p[i * PAGE];
}

static void write_pages(volatile char *p, int pages)
{
	for (int i = 0; i < pages; i++)
		p[i * PAGE] = i;
}

/* The fault counters of this process so far. */
static struct faults faults_now(void)
{
	struct faults f = { 0, 0 };

	/* TODO(1): fill in the minor and major faults of this process */
	return f;
}

/* The page frame number behind a virtual address, 0 if no page is mapped. */
static __u64 pfn_of(const void *addr)
{
	/* TODO(2): read the entry of this page from /proc/self/pagemap */
	return 0;
}

/* Prints how many faults happened since 'before'. */
__attribute__((unused))
static void report(const char *name, struct faults before)
{
	struct faults after = faults_now();

	printf("%s_min=%ld\n", name, after.min - before.min);
	printf("%s_maj=%ld\n", name, after.maj - before.maj);
}

static void do_anon(void)
{
	char *p = map_anon(ANON_PAGES);
	struct faults f;

	faults_now();		/* let the measuring code fault itself in */

	f = faults_now();
	read_pages(p, ANON_PAGES);
	report("read", f);

	f = faults_now();
	write_pages(p, ANON_PAGES);
	report("write", f);

	f = faults_now();
	write_pages(p, ANON_PAGES);
	report("again", f);
}

static int distinct(char *p, int pages)
{
	__u64 seen[ZERO_PAGES];
	int n = 0;

	for (int i = 0; i < pages; i++) {
		__u64 pfn = pfn_of(p + i * PAGE);
		int j;

		for (j = 0; j < n && seen[j] != pfn; j++)
			;
		if (j == n)
			seen[n++] = pfn;
	}
	return n;
}

static void do_zero(void)
{
	char *a = map_anon(ZERO_PAGES);
	char *b = map_anon(1);

	printf("untouched_pfn=%#llx\n", pfn_of(a));
	read_pages(a, ZERO_PAGES);
	read_pages(b, 1);
	printf("read_distinct=%d\n", distinct(a, ZERO_PAGES));
	printf("zero_pfn=%#llx\n", pfn_of(a));
	printf("other_mapping_pfn=%#llx\n", pfn_of(b));
	write_pages(a, ZERO_PAGES);
	printf("write_distinct=%d\n", distinct(a, ZERO_PAGES));
	printf("still_zero_pfn=%#llx\n", pfn_of(b));
}

__attribute__((unused))
static char *map_file(int fd, int prot, int flags)
{
	char *p = mmap(NULL, FILE_PAGES * PAGE, prot, flags, fd, 0);

	if (p == MAP_FAILED)
		die("mmap file");
	return p;
}

/* Creates FILE_PAGES pages of 'A' and makes sure they are on "disk". */
__attribute__((unused))
static int make_file(const char *path)
{
	char buf[PAGE];
	int fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644);

	if (fd < 0)
		die(path);
	memset(buf, 'A', sizeof(buf));
	for (int i = 0; i < FILE_PAGES; i++)
		if (write(fd, buf, sizeof(buf)) != sizeof(buf))
			die("write");
	if (fsync(fd))
		die("fsync");
	return fd;
}

static void do_major(const char *path)
{
	/*
	 * TODO(3): make the file, drop it from the page cache, map it and count
	 * the faults of reading it ("cold"); map it again and count ("warm").
	 */
	(void)path;
}

static void do_file(const char *path)
{
	/*
	 * TODO(3): read the file through a mapping ("read"), then write through
	 * a private and a shared mapping; print the lines the README lists.
	 */
	(void)path;
}

/* One byte through a pipe: "your turn". */
__attribute__((unused))
static void tell(int fd)
{
	if (write(fd, "x", 1) != 1)
		die("write pipe");
}

__attribute__((unused))
static void wait_for(int fd)
{
	char c;

	if (read(fd, &c, 1) != 1)
		die("read pipe");
}

__attribute__((unused))
static void show(const char *who, const volatile char *p)
{
	printf("%s_pfn=%#llx\n%s_data=%c\n", who, pfn_of((const char *)p),
	       who, p[0]);
	fflush(stdout);
}

static void do_fork(void)
{
	char *p = map_anon(1);

	p[0] = 'a';
	show("before", p);
	/*
	 * TODO(4): fork. Let the child look, then the parent write, then the
	 * child look and write. tell() and wait_for() keep them in this order.
	 */
}

/* A line in the trace, so trace.sh knows where the interesting part is. */
static void marker(const char *s)
{
	int fd = open("/sys/kernel/tracing/trace_marker", O_WRONLY);

	if (fd < 0)
		return;
	if (write(fd, s, strlen(s)) < 0)
		perror("trace_marker");
	close(fd);
}

/* A fixed piece of work for step 5. */
static void do_work(const char *path)
{
	int fd = make_file(path);	/* stays in the page cache */
	char *a = map_anon(16);
	char *b = map_anon(8);
	char *file = map_file(fd, PROT_READ, MAP_PRIVATE);

	marker("BEGIN");
	read_pages(a, 16);
	write_pages(a, 16);
	write_pages(b, 8);
	read_pages(file, FILE_PAGES);
	marker("END");
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "";

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (!strcmp(what, "anon"))
		do_anon();
	else if (!strcmp(what, "zero"))
		do_zero();
	else if (!strcmp(what, "major") && argc > 2)
		do_major(argv[2]);
	else if (!strcmp(what, "file") && argc > 2)
		do_file(argv[2]);
	else if (!strcmp(what, "fork"))
		do_fork();
	else if (!strcmp(what, "work") && argc > 2)
		do_work(argv[2]);
	else
		fprintf(stderr, "usage: faults anon|zero|fork|major|file|work [PATH]\n");
	return 0;
}
