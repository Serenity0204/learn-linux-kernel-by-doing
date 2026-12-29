// SPDX-License-Identifier: GPL-2.0
/*
 * vmademo: watch the address space while malloc(), mmap() and mprotect() work.
 *
 *   vmademo layout     where the parts of a process live
 *   vmademo malloc     brk or mmap, and when pages really arrive
 *   vmademo split      one VMA becomes three and one again
 *   vmademo thread     a second thread gets its own malloc arena
 *   vmademo commit     how much memory the kernel is willing to promise
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define KB 1024UL
#define MB (1024UL * 1024)

static void show_sizes(const char *what)
{
	unsigned long size = 0, rss = 0;
	char line[256];
	FILE *f = fopen("/proc/self/status", "r");

	while (f && fgets(line, sizeof(line), f)) {
		if (sscanf(line, "VmSize: %lu", &size) != 1 &&
		    sscanf(line, "VmRSS: %lu", &rss) != 1)
			continue;
	}
	if (f)
		fclose(f);
	printf("%-28s VmSize %6lu kB   VmRSS %6lu kB\n", what, size, rss);
}

/* Print the lines of /proc/self/maps that overlap [from, to). */
static void show_maps(unsigned long from, unsigned long to)
{
	unsigned long start, end;
	char line[512];
	FILE *f = fopen("/proc/self/maps", "r");

	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, "%lx-%lx", &start, &end) == 2 && start < to && end > from)
			fputs(line, stdout);
	if (f)
		fclose(f);
}

static void layout(void)
{
	static int in_bss;
	static int in_data = 1;
	int on_stack = 0;
	char *small = malloc(100);
	char *big = malloc(1 * MB);

	printf("code  %p\ndata  %p\nbss   %p\nsmall %p\nbig   %p\nstack %p\n\n",
	       (void *)layout, (void *)&in_data, (void *)&in_bss,
	       (void *)small, (void *)big, (void *)&on_stack);
	show_maps(0, ~0UL);
	free(small);
	free(big);
}

static void show_brk(const char *what, void *p)
{
	printf("%-28s p = %p   brk = %p\n", what, p, sbrk(0));
}

static void do_malloc(void)
{
	char *p, *q;

	/* buffer stdout in static memory, so printing does not call malloc() */
	static char out[8192];

	setvbuf(stdout, out, _IOLBF, sizeof(out));

	show_sizes("start");
	p = malloc(64 * KB);
	show_brk("malloc(64 KB)", p);
	q = malloc(64 * MB);
	show_brk("malloc(64 MB)", q);
	show_sizes("after malloc(64 MB)");
	memset(q, 1, 16 * MB);
	show_sizes("after writing 16 MB");
	memset(q, 1, 64 * MB);
	show_sizes("after writing all 64 MB");
	free(q);
	show_sizes("after free(64 MB)");
	q = malloc(1 * MB);
	show_brk("malloc(1 MB)", q);
	free(q);
	q = malloc(1 * MB);
	show_brk("free it, malloc(1 MB) again", q);
	free(q);
	free(p);
}

static void split(void)
{
	size_t page = sysconf(_SC_PAGESIZE);
	/* a fixed, far-away address: nothing next to it can merge with it */
	char *p = mmap((void *)0x10000000, 4 * page, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
	unsigned long a = (unsigned long)p, b = a + 4 * page;

	if (p == MAP_FAILED) {
		perror("mmap");
		exit(1);
	}
	puts("mmap 4 pages:");
	show_maps(a, b);
	mprotect(p + page, page, PROT_READ);
	puts("mprotect page 1 read-only:");
	show_maps(a, b);
	mprotect(p + page, page, PROT_READ | PROT_WRITE);
	puts("mprotect it back:");
	show_maps(a, b);
	munmap(p + 2 * page, page);
	puts("munmap page 2:");
	show_maps(a, b);
}

static void *worker(void *arg)
{
	char *p = malloc(100);

	printf("thread's malloc(100) = %p\n", (void *)p);
	/* the 64 MiB-aligned region around it, and what follows */
	show_maps((unsigned long)p & ~(64 * MB - 1), ((unsigned long)p & ~(64 * MB - 1)) + 64 * MB);
	free(p);
	return arg;
}

static void two_threads(void)
{
	pthread_t t;
	char *p = malloc(100);

	printf("main's   malloc(100) = %p\n", (void *)p);
	show_sizes("before the thread");
	pthread_create(&t, NULL, worker, NULL);
	pthread_join(t, NULL);
	show_sizes("after the thread");
	free(p);
}

static void try_map(size_t len, int times)
{
	int i, ok = 0;

	for (i = 0; i < times; i++)
		if (mmap(NULL, len, PROT_READ | PROT_WRITE,
			 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) != MAP_FAILED)
			ok++;
	printf("mmap %4zu MB x %2d: %2d succeeded\n", len / MB, times, ok);
}

static void commit(void)
{
	try_map(1024 * MB, 1);
	try_map(200 * MB, 10);
	show_sizes("after that");
	if (system("grep -E 'MemTotal|Commit' /proc/meminfo"))
		puts("cannot read /proc/meminfo");
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "";

	if (!strcmp(what, "layout"))
		layout();
	else if (!strcmp(what, "malloc"))
		do_malloc();
	else if (!strcmp(what, "split"))
		split();
	else if (!strcmp(what, "thread"))
		two_threads();
	else if (!strcmp(what, "commit"))
		commit();
	else
		fprintf(stderr, "usage: vmademo layout|malloc|split|thread|commit\n");
	return 0;
}
