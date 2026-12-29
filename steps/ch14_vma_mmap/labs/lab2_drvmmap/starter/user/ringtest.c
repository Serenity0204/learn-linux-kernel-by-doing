// SPDX-License-Identifier: GPL-2.0
/* ringtest map|perm|count|fill|consume: the tests of lab 14/2. */
#define _GNU_SOURCE		/* mremap() */
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "consume.h"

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

static void *map(long npages, long pgoff, int prot, int flags)
{
	return mmap(NULL, npages * pg, prot, flags, fd, pgoff * pg);
}

static char *must_map_all(void)
{
	void *p = map(LKDR_NPAGES, 0, PROT_READ | PROT_WRITE, MAP_SHARED);

	CHECK(p != MAP_FAILED, "mmap of all %d pages failed", LKDR_NPAGES);
	return p;
}

static void test_map(void)
{
	char *all = must_map_all();
	struct lkdr_hdr *hdr = (void *)all;
	char *last;

	CHECK(hdr->nslots == LKDR_NSLOTS && hdr->slot_size == 64,
	      "header: expected nslots %d, slot_size 64, got %u, %u",
	      LKDR_NSLOTS, hdr->nslots, hdr->slot_size);
	/* one page at offset 4 must be the last page of the same object */
	last = map(1, 4, PROT_READ | PROT_WRITE, MAP_SHARED);
	CHECK(last != MAP_FAILED, "mmap of 1 page at offset 4 failed");
	memcpy(last + 100, "through the second mapping", 27);
	CHECK(!strcmp(all + 4 * pg + 100, "through the second mapping"),
	      "offset 4 does not show the fifth page: vm_pgoff is ignored?");
	all[4 * pg + 100] = 0;
}

static void expect_fail(long npages, long pgoff, int prot, int flags, const char *what)
{
	void *p = map(npages, pgoff, prot, flags);

	errno = p == MAP_FAILED ? errno : 0;
	CHECK(p == MAP_FAILED, "%s: mmap should fail, but it succeeded", what);
}

static void test_perm(void)
{
	char *p;
	long huge = 1L << 40;

	expect_fail(LKDR_NPAGES + 1, 0, PROT_READ, MAP_SHARED, "one page too many");
	expect_fail(1, LKDR_NPAGES, PROT_READ, MAP_SHARED, "offset just past the end");
	expect_fail(2, LKDR_NPAGES - 1, PROT_READ, MAP_SHARED, "starts inside, ends outside");
	expect_fail(1, huge, PROT_READ, MAP_SHARED, "huge offset");
	expect_fail(1, 0, PROT_READ, MAP_PRIVATE, "MAP_PRIVATE");
	expect_fail(1, 0, PROT_READ | PROT_EXEC, MAP_SHARED, "PROT_EXEC");

	p = map(1, 0, PROT_READ, MAP_SHARED);
	CHECK(p != MAP_FAILED, "a read-only mapping of one page should work");
	CHECK(mprotect(p, pg, PROT_READ | PROT_EXEC) != 0,
	      "mprotect(PROT_EXEC) succeeded: VM_MAYEXEC is still set");
	munmap(p, pg);

	p = must_map_all();
	errno = 0;
	CHECK(mremap(p, LKDR_NPAGES * pg, 64 * pg, MREMAP_MAYMOVE) == MAP_FAILED,
	      "mremap() could grow the mapping: VM_DONTEXPAND is missing");
	munmap(p, LKDR_NPAGES * pg);
}

static int mappings(void)
{
	FILE *f = fopen("/sys/class/misc/lkdring/mappings", "r");
	int n = -1;

	CHECK(f && fscanf(f, "%d", &n) == 1, "cannot read the mappings counter");
	fclose(f);
	return n;
}

#define COUNT(want, when) do {							\
	int got = mappings(), exp = (want);					\
	errno = 0;								\
	CHECK(got == exp, "%s: expected %d mappings, got %d", when, exp, got);	\
} while (0)

static void test_count(void)
{
	char *p;
	int status;
	pid_t pid;

	COUNT(0, "before mmap");
	p = must_map_all();
	COUNT(1, "after mmap");
	pid = fork();
	if (!pid) {
		COUNT(2, "in the child after fork");
		_exit(0);
	}
	waitpid(pid, &status, 0);
	CHECK(!status, "the child failed");
	COUNT(1, "after the child exited");
	CHECK(!munmap(p + 2 * pg, pg), "munmap of the middle page failed");
	COUNT(2, "after punching a hole in the middle (the VMA was split)");
	munmap(p, LKDR_NPAGES * pg);
	COUNT(0, "after munmap of everything");

	p = must_map_all();
	close(fd);
	COUNT(1, "after close(fd): the mapping stays");
	((struct lkdr_hdr *)p)->nslots = LKDR_NSLOTS;
	munmap(p, LKDR_NPAGES * pg);
	COUNT(0, "after the last munmap");
}

static void test_fill(void)
{
	char *p = must_map_all();
	struct lkdr_hdr *hdr = (void *)p;
	struct lkdr_rec *slots = (void *)(p + pg);
	__u32 i, h;
	long n;

	/* start from an empty ring, whatever ran before */
	h = __atomic_load_n(&hdr->head, __ATOMIC_ACQUIRE);
	hdr->tail = h;
	n = ioctl(fd, LKDR_FILL);
	CHECK(n == LKDR_NSLOTS, "first LKDR_FILL: expected %d records, got %ld",
	      LKDR_NSLOTS, n);
	CHECK(hdr->head == h + LKDR_NSLOTS, "head: expected %u, got %u",
	      h + LKDR_NSLOTS, hdr->head);
	for (i = h; i != h + LKDR_NSLOTS; i++) {
		struct lkdr_rec *r = &slots[i % LKDR_NSLOTS];
		char want[32];

		snprintf(want, sizeof(want), "record %u", i);
		errno = 0;
		CHECK(r->seq == i && r->square == i * i && !strcmp(r->text, want),
		      "slot %u: expected seq %u \"%s\", got seq %u \"%.20s\"",
		      i % LKDR_NSLOTS, i, want, r->seq, r->text);
	}
	n = ioctl(fd, LKDR_FILL);
	CHECK(n == 0, "LKDR_FILL on a full ring: expected 0, got %ld", n);
	hdr->tail = h + 10;
	n = ioctl(fd, LKDR_FILL);
	CHECK(n == 10, "after consuming 10: expected 10 new records, got %ld", n);

	/* a broken or hostile program writes nonsense into tail */
	hdr->tail = hdr->head + 1;
	n = ioctl(fd, LKDR_FILL);
	CHECK(n == -1 && errno == EINVAL, "tail ahead of head: expected EINVAL, got %ld", n);
	hdr->tail = hdr->head - LKDR_NSLOTS - 1;
	n = ioctl(fd, LKDR_FILL);
	CHECK(n == -1 && errno == EINVAL, "tail far behind head: expected EINVAL, got %ld", n);
	hdr->tail = hdr->head;
	printf("    filled, refilled, and two bad tails refused\n");
}

#define TOTAL	200000

static void test_consume(void)
{
	char *p = must_map_all();
	struct lkdr_hdr *hdr = (void *)p;
	struct lkdr_rec *slots = (void *)(p + pg);
	struct lkdr_rec r;
	__u32 start, next;
	long idle = 0;
	int status;
	pid_t pid;

	start = __atomic_load_n(&hdr->head, __ATOMIC_ACQUIRE);
	next = start;
	hdr->tail = start;

	pid = fork();
	if (!pid) {	/* the producer: keeps the ring full until we are done */
		while (__atomic_load_n(&hdr->head, __ATOMIC_ACQUIRE) - start < TOTAL) {
			if (ioctl(fd, LKDR_FILL) < 0)
				_exit(1);
			sched_yield();
		}
		_exit(0);
	}
	while (next - start < TOTAL) {
		if (!ring_pop(hdr, slots, &r)) {
			errno = 0;
			if (++idle > 20000000) {
				kill(pid, 9);
				CHECK(0, "stuck after %u records: ring_pop() is empty",
				      next - start);
			}
			if (!(idle & 1023))
				sched_yield();
			continue;
		}
		idle = 0;
		if (r.seq != next || r.square != next * next) {
			errno = 0;
			kill(pid, 9);
			CHECK(0, "record %u: got seq %u square %u", next, r.seq, r.square);
		}
		next++;
	}
	waitpid(pid, &status, 0);
	errno = 0;
	CHECK(!status, "the producer failed");
	printf("    %u records consumed in order, last: \"%s\"\n", next - start, r.text);
}

int main(int argc, char **argv)
{
	const char *t = argc > 1 ? argv[1] : "";

	pg = sysconf(_SC_PAGESIZE);
	fd = open("/dev/lkdring", O_RDWR);
	CHECK(fd >= 0, "cannot open /dev/lkdring");
	if (!strcmp(t, "map"))
		test_map();
	else if (!strcmp(t, "perm"))
		test_perm();
	else if (!strcmp(t, "count"))
		test_count();
	else if (!strcmp(t, "fill"))
		test_fill();
	else if (!strcmp(t, "consume"))
		test_consume();
	else
		return 2;
	return 0;
}
