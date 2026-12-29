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
	struct rusage ru;

	if (getrusage(RUSAGE_SELF, &ru))
		die("getrusage");
	f.min = ru.ru_minflt;
	f.maj = ru.ru_majflt;
	return f;
}

/* The page frame number behind a virtual address, 0 if no page is mapped. */
static __u64 pfn_of(const void *addr)
{
	__u64 entry = 0;
	int fd = open("/proc/self/pagemap", O_RDONLY);

	if (fd < 0)
		die("pagemap");
	if (pread(fd, &entry, sizeof(entry),
		  (uintptr_t)addr / PAGE * sizeof(entry)) != sizeof(entry))
		die("read pagemap");
	close(fd);
	if (!(entry & (1ULL << 63)))		/* not present */
		return 0;
	return entry & ((1ULL << 55) - 1);	/* bits 0-54 */
}

/* Prints how many faults happened since 'before'. */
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

static char *map_file(int fd, int prot, int flags)
{
	char *p = mmap(NULL, FILE_PAGES * PAGE, prot, flags, fd, 0);

	if (p == MAP_FAILED)
		die("mmap file");
	return p;
}

/* Creates FILE_PAGES pages of 'A' and makes sure they are on "disk". */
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
	int fd = make_file(path);
	struct faults f;
	char *p;

	/* Ask the kernel to forget the cached pages of the file. */
	if (posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED))
		die("fadvise");
	p = map_file(fd, PROT_READ, MAP_PRIVATE);
	faults_now();
	f = faults_now();
	read_pages(p, FILE_PAGES);
	report("cold", f);
	munmap(p, FILE_PAGES * PAGE);

	/* Cached now: a new mapping only needs page table entries. */
	p = map_file(fd, PROT_READ, MAP_PRIVATE);
	f = faults_now();
	read_pages(p, FILE_PAGES);
	report("warm", f);
	close(fd);
}

static void do_file(const char *path)
{
	int fd = make_file(path);
	__u64 cache;
	struct faults f;
	char *ro, *pr, *sh;
	char c = 0;

	/* 1. The file is in the page cache: count the faults of reading it. */
	ro = map_file(fd, PROT_READ, MAP_PRIVATE);
	faults_now();
	f = faults_now();
	read_pages(ro, FILE_PAGES);
	report("read", f);
	cache = pfn_of(ro);

	/* 2. Writing to a private mapping copies the page. */
	pr = map_file(fd, PROT_READ | PROT_WRITE, MAP_PRIVATE);
	read_pages(pr, 1);
	printf("private_read_same=%d\n", pfn_of(pr) == cache);
	pr[0] = 'P';
	printf("private_write_same=%d\n", pfn_of(pr) == cache);
	if (pread(fd, &c, 1, 0) != 1)
		die("pread");
	printf("file_after_private=%c\n", c);

	/* 3. Writing to a shared mapping writes the page cache itself. */
	sh = map_file(fd, PROT_READ | PROT_WRITE, MAP_SHARED);
	sh[0] = 'S';
	printf("shared_write_same=%d\n", pfn_of(sh) == cache);
	if (pread(fd, &c, 1, 0) != 1)
		die("pread");
	printf("file_after_shared=%c\n", c);
	printf("private_still=%c\n", pr[0]);
	close(fd);
}

/* One byte through a pipe: "your turn". */
static void tell(int fd)
{
	if (write(fd, "x", 1) != 1)
		die("write pipe");
}

static void wait_for(int fd)
{
	char c;

	if (read(fd, &c, 1) != 1)
		die("read pipe");
}

static void show(const char *who, const volatile char *p)
{
	printf("%s_pfn=%#llx\n%s_data=%c\n", who, pfn_of((const char *)p),
	       who, p[0]);
	fflush(stdout);
}

static void do_fork(void)
{
	char *p = map_anon(1);
	int to_child[2], to_parent[2];
	struct faults f;
	pid_t pid;

	p[0] = 'a';
	if (pipe(to_child) || pipe(to_parent))
		die("pipe");
	show("before", p);

	pid = fork();
	if (pid < 0)
		die("fork");
	if (pid == 0) {
		show("child_start", p);
		tell(to_parent[1]);

		wait_for(to_child[0]);		/* the parent has written */
		show("child_later", p);
		f = faults_now();
		p[0] = 'c';
		report("child_write", f);
		show("child_wrote", p);
		exit(0);
	}

	wait_for(to_parent[0]);
	f = faults_now();
	p[0] = 'b';
	report("parent_write", f);
	show("parent_wrote", p);
	tell(to_child[1]);
	if (waitpid(pid, NULL, 0) != pid)
		die("waitpid");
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
