// SPDX-License-Identifier: GPL-2.0
/* pintest count|write|errors|keep|dirty|limit: the tests of lab 14/3. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include "lkdpin.h"

static long pg;
static int fd;

#define CHECK(cond, ...) do {					\
	if (!(cond)) {						\
		printf("    " __VA_ARGS__);			\
		if (errno)					\
			printf(" (errno: %s)", strerror(errno));	\
		printf("\n");					\
		exit(1);					\
	}							\
} while (0)

static long ask(unsigned int cmd, void *addr, size_t len, int value)
{
	struct lkdp_buf b = { .addr = (unsigned long)addr, .len = len, .value = value };

	errno = 0;
	return ioctl(fd, cmd, &b);
}

static char *pages(int n, int prot)
{
	char *p = mmap(NULL, n * pg, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

	CHECK(p != MAP_FAILED, "mmap failed");
	return p;
}

static long acquired;	/* set by outstanding(): all pins ever taken */

/* pins that have been taken and not given back, system wide */
static long outstanding(void)
{
	long got = 0, put = 0;
	char name[64];
	long v;
	FILE *f;
	int r = open("/proc/sys/vm/stat_refresh", O_WRONLY);

	/* the counters are kept per CPU: fold them before reading */
	CHECK(r >= 0 && write(r, "1", 1) == 1, "cannot write /proc/sys/vm/stat_refresh");
	close(r);
	f = fopen("/proc/vmstat", "r");

	CHECK(f, "cannot open /proc/vmstat");
	while (fscanf(f, "%63s %ld", name, &v) == 2) {
		if (!strcmp(name, "nr_foll_pin_acquired"))
			got = v;
		if (!strcmp(name, "nr_foll_pin_released"))
			put = v;
	}
	fclose(f);
	acquired = got;
	return got - put;
}

static long vmlck_kb(void)
{
	char line[128];
	long v = -1;
	FILE *f = fopen("/proc/self/status", "r");

	CHECK(f, "cannot open /proc/self/status");
	while (fgets(line, sizeof(line), f))
		sscanf(line, "VmLck: %ld", &v);
	fclose(f);
	return v;
}

/* All bytes of p[0..len) are c? Returns the first offset that is not, or -1. */
static long differs(const char *p, size_t len, char c)
{
	size_t i;

	for (i = 0; i < len; i++)
		if (p[i] != c)
			return i;
	return -1;
}

static void test_count(void)
{
	static const struct { long off, len, npages; } t[] = {
		{ 0, 1, 1 }, { 0, 4096, 1 }, { 0, 4097, 2 }, { 4095, 1, 1 },
		{ 4095, 2, 2 }, { 100, 3 * 4096, 4 },
	};
	char *p = pages(8, PROT_READ | PROT_WRITE);
	long before = outstanding(), taken = acquired, npages = 0;
	unsigned int i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		long n = ask(LKDP_FILL, p + t[i].off, t[i].len, 0);

		CHECK(n == t[i].npages, "offset %ld, %ld bytes: expected %ld pages, got %ld",
		      t[i].off, t[i].len, t[i].npages, n);
		npages += t[i].npages;
	}
	errno = 0;
	CHECK(outstanding() == before, "%ld pins were not given back", outstanding() - before);
	CHECK(acquired - taken >= npages,
	      "the right page counts, but the pages were never pinned (%ld pins, expected %ld)",
	      acquired - taken, npages);
}

static void test_write(void)
{
	char *p = pages(8, PROT_READ | PROT_WRITE);
	long off = pg - 100, len = 2 * pg + 200, bad;

	memset(p, '.', 8 * pg);
	CHECK(ask(LKDP_FILL, p + off, len, 'K') > 0, "LKDP_FILL failed");
	bad = differs(p + off, len, 'K');
	CHECK(bad < 0, "byte %ld of the buffer was not written", bad);
	CHECK(differs(p, off, '.') < 0, "bytes before the buffer were changed");
	CHECK(differs(p + off + len, 8 * pg - off - len, '.') < 0,
	      "bytes after the buffer were changed");
	/* memory that was never touched: pinning has to allocate it */
	p = pages(4, PROT_READ | PROT_WRITE);
	CHECK(ask(LKDP_FILL, p, 4 * pg, 'Z') == 4, "LKDP_FILL on untouched memory failed");
	CHECK(differs(p, 4 * pg, 'Z') < 0, "untouched memory was not filled");
}

static void expect(void *addr, size_t len, int err, const char *what)
{
	long before = outstanding();
	long n = ask(LKDP_FILL, addr, len, 1);

	CHECK(n == -1 && errno == err, "%s: expected \"%s\", got %ld", what, strerror(err), n);
	errno = 0;
	CHECK(outstanding() == before, "%s: %ld pages stayed pinned", what, outstanding() - before);
}

static void test_errors(void)
{
	char *p = pages(4, PROT_READ | PROT_WRITE);
	char *ro = pages(2, PROT_READ);

	expect(p, 0, EINVAL, "length 0");
	expect(p, LKDP_MAX_LEN + 1, EINVAL, "too long");
	expect(p, ~0ull, EINVAL, "length that overflows");
	expect((void *)0xffff000000000000ul, 16, EFAULT, "a kernel address");
	expect(ro, pg, EFAULT, "a read-only buffer");
	CHECK(!munmap(p + 2 * pg, pg), "munmap failed");
	expect(p, 4 * pg, EFAULT, "a hole after two good pages");
}

static void test_keep(void)
{
	char *p = pages(4, PROT_READ | PROT_WRITE), *q;
	long before = outstanding();
	int status, go[2];
	pid_t pid;
	char c;

	CHECK(ioctl(fd, LKDP_POKE, 1) == -1 && errno == ENXIO, "POKE before REGISTER should fail");
	CHECK(ask(LKDP_REGISTER, p, 4 * pg, 0) == 4, "LKDP_REGISTER failed");
	CHECK(ask(LKDP_REGISTER, p, pg, 0) == -1 && errno == EBUSY,
	      "second REGISTER should be EBUSY");
	CHECK(outstanding() == before + 4,
	      "expected 4 pinned pages, got %ld", outstanding() - before);
	CHECK(!ioctl(fd, LKDP_POKE, 'A'), "LKDP_POKE failed");
	CHECK(differs(p, 4 * pg, 'A') < 0, "POKE did not reach the buffer");

	/* fork: without the pin, writing would now move us to a new page */
	CHECK(!pipe(go), "pipe failed");
	pid = fork();
	if (!pid) {
		close(go[1]);
		_exit(read(go[0], &c, 1) < 0);	/* stay alive until the parent closes */
	}
	close(go[0]);
	p[0] = 'x';
	CHECK(!ioctl(fd, LKDP_POKE, 'B'), "LKDP_POKE failed");
	CHECK(differs(p, 4 * pg, 'B') < 0, "after fork, POKE no longer reaches the buffer");
	close(go[1]);
	waitpid(pid, &status, 0);

	/* a new mapping at the same address is different memory */
	CHECK(!munmap(p, 4 * pg), "munmap failed");
	q = mmap(p, 4 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
	CHECK(q == p, "mmap at the old address failed");
	memset(q, 0, 4 * pg);
	CHECK(!ioctl(fd, LKDP_POKE, 'C'), "LKDP_POKE failed");
	CHECK(differs(q, 4 * pg, 0) < 0,
	      "the new mapping changed: the driver must keep the pages it pinned, not the address");

	CHECK(!ioctl(fd, LKDP_UNREGISTER), "LKDP_UNREGISTER failed");
	CHECK(outstanding() == before, "UNREGISTER left %ld pins", outstanding() - before);

	/* a program that exits without UNREGISTER */
	close(fd);
	pid = fork();
	if (!pid) {
		fd = open("/dev/lkdpin", O_RDWR);
		_exit(ask(LKDP_REGISTER, p, 4 * pg, 0) != 4);
	}
	waitpid(pid, &status, 0);
	CHECK(!status, "REGISTER in the child failed");
	CHECK(outstanding() == before, "after exit without UNREGISTER, %ld pages stay pinned",
	      outstanding() - before);
}

/*
 * A page written through the kernel mapping has a clean PTE: only the unpin can
 * say that it changed. MADV_FREE makes the kernel look at exactly that: it may
 * throw the page away unless somebody marked it dirty after the call.
 */
static void test_dirty(void)
{
	cpu_set_t one;
	char *p, *unused;

	/* MADV_COLD and friends flush the page lists of the current CPU only */
	CPU_ZERO(&one);
	CPU_SET(0, &one);
	CHECK(!sched_setaffinity(0, sizeof(one), &one), "sched_setaffinity failed");
	p = pages(4, PROT_READ | PROT_WRITE);
	unused = pages(4, PROT_READ | PROT_WRITE);
	memset(p, 'a', 4 * pg);
	memset(unused, 'a', 4 * pg);
	CHECK(!madvise(p, 4 * pg, MADV_COLD) && !madvise(unused, 4 * pg, MADV_COLD),
	      "MADV_COLD failed");
	CHECK(ask(LKDP_REGISTER, p, 4 * pg, 0) == 4, "LKDP_REGISTER failed");
	CHECK(!madvise(p, 4 * pg, MADV_FREE) && !madvise(unused, 4 * pg, MADV_FREE),
	      "MADV_FREE failed");
	CHECK(!ioctl(fd, LKDP_POKE, 'D'), "LKDP_POKE failed");
	CHECK(!ioctl(fd, LKDP_UNREGISTER), "LKDP_UNREGISTER failed");
	CHECK(!madvise(p, 4 * pg, MADV_PAGEOUT) && !madvise(unused, 4 * pg, MADV_PAGEOUT),
	      "MADV_PAGEOUT failed");
	errno = 0;
	CHECK(differs(unused, 4 * pg, 0) < 0,
	      "test setup: the kernel did not reclaim the MADV_FREE pages");
	CHECK(differs(p, 4 * pg, 'D') < 0,
	      "data written through the pin was thrown away: unpin without marking the pages dirty?");
}

static void test_limit(void)
{
	char *p = pages(64, PROT_READ | PROT_WRITE);
	long lck = vmlck_kb();
	struct rlimit rl = { 16 * pg, 16 * pg };
	int status;
	pid_t pid;

	CHECK(ask(LKDP_REGISTER, p, 8 * pg, 0) == 8, "LKDP_REGISTER failed");
	CHECK(vmlck_kb() == lck + 8 * pg / 1024, "VmLck: expected %ld kB, got %ld kB",
	      lck + 8 * pg / 1024, vmlck_kb());
	CHECK(!ioctl(fd, LKDP_UNREGISTER), "LKDP_UNREGISTER failed");
	CHECK(vmlck_kb() == lck,
	      "after UNREGISTER: VmLck expected %ld kB, got %ld kB", lck, vmlck_kb());

	pid = fork();
	if (!pid) {	/* an ordinary user with a memlock limit of 16 pages */
		CHECK(!setrlimit(RLIMIT_MEMLOCK, &rl) && !setuid(1000), "cannot drop privileges");
		CHECK(ask(LKDP_REGISTER, p, 32 * pg, 0) == -1 && errno == ENOMEM,
		      "32 pages with a limit of 16: expected ENOMEM");
		CHECK(ask(LKDP_REGISTER, p, 8 * pg, 0) == 8,
		      "8 pages with a limit of 16 should work");
		_exit(0);
	}
	waitpid(pid, &status, 0);
	CHECK(!status, "the unprivileged child failed");
}

int main(int argc, char **argv)
{
	const char *t = argc > 1 ? argv[1] : "";

	pg = sysconf(_SC_PAGESIZE);
	fd = open("/dev/lkdpin", O_RDWR);
	CHECK(fd >= 0, "cannot open /dev/lkdpin");
	if (!strcmp(t, "count"))
		test_count();
	else if (!strcmp(t, "write"))
		test_write();
	else if (!strcmp(t, "errors"))
		test_errors();
	else if (!strcmp(t, "keep"))
		test_keep();
	else if (!strcmp(t, "dirty"))
		test_dirty();
	else if (!strcmp(t, "limit"))
		test_limit();
	else
		return 2;
	return 0;
}
