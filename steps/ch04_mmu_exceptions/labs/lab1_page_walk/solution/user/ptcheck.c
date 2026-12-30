// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 04/1: asks /dev/ptwalk about addresses and checks the answers against
 * sources the module does not control: the address arithmetic, pagemap,
 * the kernel's own page table dump, /proc/iomem and /proc/kallsyms.
 *
 *   ptcheck N            run the test of step N
 *   ptcheck demo         walk one user and one kernel address and print them
 *   ptcheck walk PID VA  print one walk (PID 0: this process)
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "ptwalk.h"

#define PAGE 4096UL
#define BASE 0x200000000000UL	/* nothing else is mapped near here */
#define OA(d) (((d) >> 12) & ((1ULL << 36) - 1))	/* bits 47:12 */

static int fd;
static const char *const names[] = { "PTW_MAPPED", "PTW_NONE",
				     "PTW_NOT_VALID", "PTW_NO_VMA" };

static void fail(const char *fmt, ...)
	__attribute__((format(printf, 1, 2), noreturn));

static void fail(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	printf("    ");
	vprintf(fmt, ap);
	printf("\n");
	va_end(ap);
	exit(1);
}

static const char *name(uint32_t status)
{
	return status < 4 ? names[status] : "?";
}

/* 0, or an errno value */
static int try_walk(int pid, uint64_t va, struct ptw_req *req)
{
	memset(req, 0, sizeof(*req));
	req->va = va;
	req->pid = pid ? pid : getpid();
	return ioctl(fd, PTW_IOC_WALK, req) ? errno : 0;
}

static struct ptw_req walk(int pid, uint64_t va)
{
	struct ptw_req req;
	int err = try_walk(pid, va, &req);

	if (err)
		fail("walk of %#" PRIx64 " failed: %s", va, strerror(err));
	return req;
}

static void print(const struct ptw_req *r)
{
	int i, last = r->status == PTW_NO_VMA ? -1 : (int)r->level;

	printf("va %#018llx  idx %u %u %u %u  offset %#x\n",
	       r->va, r->idx[0], r->idx[1], r->idx[2], r->idx[3], r->offset);
	for (i = 0; i <= last; i++)
		printf("  L%d  %#018llx\n", i, r->desc[i]);
	printf("  %s", name(r->status));
	if (r->status == PTW_MAPPED)
		printf("  pa %#llx  size %llu KiB", r->pa, r->size >> 10);
	else if (r->status != PTW_NO_VMA)
		printf("  at level %u%s", r->level,
		       r->present ? "  (pte_present: yes)" : "");
	printf("\n");
}

static uint64_t pagemap_pfn(int pid, uint64_t va)
{
	char path[64];
	uint64_t e = 0;
	int f;

	snprintf(path, sizeof(path), "/proc/%d/pagemap", pid ? pid : getpid());
	f = open(path, O_RDONLY);
	if (f < 0 || pread(f, &e, 8, va / PAGE * 8) != 8)
		fail("cannot read %s", path);
	close(f);
	if (!(e >> 63))
		fail("pagemap says %#" PRIx64 " is not present", va);
	return e & ((1ULL << 55) - 1);
}

static char *map_at(uint64_t va, size_t len)
{
	char *p = mmap((void *)va, len, PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
		       -1, 0);

	if (p == MAP_FAILED)
		fail("mmap at %#" PRIx64 ": %s", va, strerror(errno));
	return p;
}

static void step1(void)
{
	static const uint64_t addr[] = {
		0x0000000000000000, 0x0000000000001000, 0x0000aaaabbbbcdef,
		0x0000ffffffffffff, 0x0000008040201003, 0xffff000000001234,
		0xffff800080010000, 0xfffffdffc0000008,
	};
	unsigned int i, l;

	for (i = 0; i < sizeof(addr) / sizeof(addr[0]); i++) {
		struct ptw_req r = walk(0, addr[i]);

		for (l = 0; l < 4; l++) {
			unsigned int want = (addr[i] >> (39 - 9 * l)) % 512;

			if (r.idx[l] != want)
				fail("va %#" PRIx64 ": level %u index should be %u, got %u",
				     addr[i], l, want, r.idx[l]);
		}
		if (r.offset != addr[i] % PAGE)
			fail("va %#" PRIx64 ": offset should be %#lx, got %#x",
			     addr[i], (unsigned long)(addr[i] % PAGE), r.offset);
	}
}

static void check_page(int pid, const void *p, const char *what)
{
	uint64_t va = (uintptr_t)p;
	struct ptw_req r = walk(pid, va);
	uint64_t pfn = pagemap_pfn(pid, va);
	int l;

	if (r.status != PTW_MAPPED || r.level != 3 || r.size != PAGE)
		fail("%s: expected PTW_MAPPED at level 3, 4096 bytes; got %s at level %u, %llu bytes",
		     what, name(r.status), r.level, r.size);
	if (r.pa >> 12 != pfn)
		fail("%s: pagemap says frame %#" PRIx64 ", you say %#llx",
		     what, pfn, r.pa >> 12);
	if (r.pa % PAGE != va % PAGE)
		fail("%s: the low 12 bits of pa must be those of va", what);
	for (l = 0; l < 3; l++)
		if ((r.desc[l] & 3) != 3)
			fail("%s: desc[%d] = %#llx is not a table descriptor",
			     what, l, r.desc[l]);
	if ((r.desc[3] & 3) != 3 || OA(r.desc[3]) != pfn)
		fail("%s: desc[3] = %#llx does not point to frame %#" PRIx64,
		     what, r.desc[3], pfn);
}

static void step2(void)
{
	static const char rodata[] = "read me";
	char *p = map_at(BASE, 4 * PAGE), *z = map_at(BASE + 8 * PAGE, PAGE);
	int to_child[2], to_parent[2], pid, i;
	char c = 0;

	for (i = 0; i < 4; i++) {
		p[i * PAGE] = i;
		check_page(0, p + i * PAGE + 100 * i, "a written anonymous page");
	}
	c = *(volatile char *)z;	/* read only: the shared zero page */
	check_page(0, z, "a page that was only read");
	check_page(0, rodata, "a page of the program file");
	check_page(0, (void *)step2, "a page of code");

	/* the same address in another process is another frame */
	if (pipe(to_child) || pipe(to_parent))
		fail("pipe");
	fflush(stdout);
	pid = fork();
	if (pid < 0)
		fail("fork");
	if (!pid) {
		close(to_child[1]);
		p[0] = 100;	/* copy on write */
		if (write(to_parent[1], &c, 1) != 1 || read(to_child[0], &c, 1) != 1)
			_exit(1);
		_exit(0);
	}
	if (read(to_parent[0], &c, 1) != 1)
		fail("the child died");
	check_page(pid, p, "the child's copy of a page");
	check_page(0, p, "the parent's page after the child wrote");
	if (walk(pid, BASE).pa == walk(0, BASE).pa)
		fail("parent and child report the same frame: do you use pid?");
	if (write(to_child[1], &c, 1) != 1)
		fail("write");
	waitpid(pid, NULL, 0);
}

static void expect(uint64_t va, uint32_t status, int level, const char *what)
{
	struct ptw_req r = walk(0, va);

	if (r.status != status || (level >= 0 && r.level != (uint32_t)level))
		fail("%s (%#" PRIx64 "): expected %s%s%.0d, got %s at level %u",
		     what, va, name(status), level >= 0 ? " at level " : "",
		     level > 0 ? level : 0, name(r.status), r.level);
}

static void step3(void)
{
	char *p = map_at(BASE, 2 * PAGE);
	struct ptw_req r;
	uint64_t pfn;
	int err;

	map_at(BASE + (2UL << 20), PAGE);
	map_at(BASE + (1UL << 30), PAGE);
	map_at(BASE + (1UL << 39), PAGE);
	p[0] = 1;	/* the tables that lead to BASE exist now */

	expect(BASE + PAGE, PTW_NONE, 3, "untouched page next to a touched one");
	expect(BASE + (2UL << 20), PTW_NONE, 2, "untouched page 2 MiB away");
	expect(BASE + (1UL << 30), PTW_NONE, 1, "untouched page 1 GiB away");
	expect(BASE + (1UL << 39), PTW_NONE, 0, "untouched page 512 GiB away");
	expect(BASE + 3 * PAGE, PTW_NO_VMA, -1, "no VMA, but tables exist");
	expect(0x1000, PTW_NO_VMA, -1, "no VMA near address 0");

	pfn = pagemap_pfn(0, BASE);
	mprotect(p, PAGE, PROT_NONE);
	r = walk(0, BASE);
	if (r.status != PTW_NOT_VALID || r.level != 3)
		fail("PROT_NONE page: expected PTW_NOT_VALID at level 3, got %s at level %u",
		     name(r.status), r.level);
	if (!r.present)
		fail("PROT_NONE page: Linux still calls it present (pte_present)");
	if (OA(r.desc[3]) != pfn || pagemap_pfn(0, BASE) != pfn)
		fail("PROT_NONE page: the descriptor should still hold frame %#" PRIx64,
		     pfn);

	err = try_walk(0, 0x0001000000000000UL, &r);
	if (err != EINVAL)
		fail("a non-canonical address: expected EINVAL, got %s",
		     err ? strerror(err) : "success");
	err = try_walk(9999999, BASE, &r);
	if (err != ESRCH)
		fail("a pid that does not exist: expected ESRCH, got %s",
		     err ? strerror(err) : "success");
	err = try_walk(2, BASE, &r);
	if (err != ESRCH)
		fail("a kernel thread has no user tables: expected ESRCH, got %s",
		     err ? strerror(err) : "success");
}

/* the first number on the line of /proc/iomem that contains key */
static uint64_t iomem(const char *key)
{
	char line[256];
	FILE *f = fopen("/proc/iomem", "r");

	while (f && fgets(line, sizeof(line), f))
		if (strstr(line, key)) {
			fclose(f);
			return strtoull(line, NULL, 16);
		}
	fail("no '%s' in /proc/iomem", key);
}

static uint64_t symbol(const char *want)
{
	char sym[128], type;
	unsigned long long a;
	FILE *f = fopen("/proc/kallsyms", "r");

	while (f && fscanf(f, "%llx %c %127s%*[^\n]", &a, &type, sym) == 3)
		if (!strcmp(sym, want)) {
			fclose(f);
			return a;
		}
	fail("no symbol %s", want);
}

struct range {
	uint64_t start, end;
	int found;
};

static void check_kernel(uint64_t va, uint64_t pa, int level, uint64_t size,
			 const char *what)
{
	struct ptw_req r = walk(0, va);

	if (r.status != PTW_MAPPED || r.level != (uint32_t)level || r.size != size)
		fail("%s (%#" PRIx64 "): expected PTW_MAPPED at level %d, %" PRIu64
		     " KiB; got %s at level %u, %llu KiB", what, va, level,
		     size >> 10, name(r.status), r.level, r.size >> 10);
	if (r.pa != pa)
		fail("%s (%#" PRIx64 "): pa should be %#" PRIx64 ", got %#llx",
		     what, va, pa, r.pa);
	if ((r.desc[level] & 3) != (level == 3 ? 3U : 1U))
		fail("%s: desc[%d] = %#llx has the wrong type bits",
		     what, level, r.desc[level]);
}

static void step4(void)
{
	struct range page = {}, block = {}, hole = {}, image = {};
	uint64_t linear = 0, ram, code, text;
	char line[256];
	int lin = 0, vm = 0;
	FILE *f = fopen("/sys/kernel/debug/kernel_page_tables", "r");

	if (!f)
		fail("cannot open kernel_page_tables");
	while (fgets(line, sizeof(line), f)) {
		unsigned long long a, b;
		int blk;

		if (line[0] == '-') {	/* "---[ Linear Mapping start ]---" */
			lin = !!strstr(line, "Linear Mapping start");
			vm = !!strstr(line, "vmalloc() area");
			continue;
		}
		if (sscanf(line, "0x%llx-0x%llx", &a, &b) != 2)
			continue;
		blk = strstr(line, " PMD ") && strstr(line, " BLK ");
		if (lin && !linear)
			linear = a;
		if (lin && !page.found && strstr(line, " PTE ") && strstr(line, "AF"))
			page = (struct range){ a, b, 1 };
		if (lin && !block.found && blk)
			block = (struct range){ a, b, 1 };
		if (lin && !hole.found && strstr(line, " PGD"))
			hole = (struct range){ a, b, 1 };
		if (vm && !image.found && blk)
			image = (struct range){ a, b, 1 };
	}
	fclose(f);
	if (!page.found || !block.found || !hole.found || !image.found)
		fail("kernel_page_tables does not look as expected");

	ram = iomem("System RAM");
	code = iomem("Kernel code");
	text = symbol("_text");

	check_kernel(page.start + 0x123, page.start - linear + ram + 0x123,
		     3, PAGE, "linear map, page");
	check_kernel(page.end - 8, page.end - 8 - linear + ram,
		     3, PAGE, "linear map, another page");
	check_kernel(block.start + 0x123456, block.start - linear + ram + 0x123456,
		     2, 2 << 20, "linear map, 2 MiB block");
	check_kernel(image.start + 0x1234, code + (image.start - text) + 0x1234,
		     2, 2 << 20, "kernel code, 2 MiB block");
	expect(hole.start + 0x1000, PTW_NONE, 0, "a hole in kernel space");
}

static long mem_free_kib(void)
{
	char line[128];
	long kib = 0;
	FILE *f = fopen("/proc/meminfo", "r");

	while (f && fgets(line, sizeof(line), f))
		if (sscanf(line, "MemFree: %ld", &kib) == 1)
			break;
	if (f)
		fclose(f);
	return kib;
}

/* walk and accept every answer that is possible while the target changes */
static void walk_moving(int pid, uint64_t va)
{
	struct ptw_req r;
	int err = try_walk(pid, va, &r);

	if (err && err != ESRCH)
		fail("walking a changing process: %s", strerror(err));
	if (!err && r.status > PTW_NO_VMA)
		fail("walking a changing process: status %u", r.status);
}

static void step5(void)
{
	const size_t big = 128UL << 20;
	int pipefd[2], pid, i, j;
	long before, after;
	struct ptw_req r;
	char c = 0;

	/* processes that exit while we look at them */
	fflush(stdout);
	for (i = 0; i < 100; i++) {
		pid = fork();
		if (pid < 0)
			fail("fork");
		if (!pid) {
			map_at(BASE, PAGE)[0] = 1;
			_exit(0);
		}
		for (j = 0; j < 50; j++)
			walk_moving(pid, BASE);
		waitpid(pid, NULL, 0);
	}

	/* page tables that come and go */
	pid = fork();
	if (pid < 0)
		fail("fork");	/* or kill(-1) below would hit everybody */
	if (!pid) {
		for (;;) {
			char *p = map_at(BASE, 4UL << 20);

			for (i = 0; i < 1024; i += 64)
				p[i * PAGE] = 1;
			munmap(p, 4UL << 20);
		}
	}
	for (i = 0; i < 30000; i++)
		walk_moving(pid, BASE + (i % 16) * 64 * PAGE);
	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);

	/* a walk must not keep the address space alive */
	before = mem_free_kib();
	if (pipe(pipefd))
		fail("pipe");
	pid = fork();
	if (pid < 0)
		fail("fork");
	if (!pid) {
		char *p = map_at(BASE, big);

		for (i = 0; i < (int)(big / PAGE); i++)
			p[i * PAGE] = 1;
		if (write(pipefd[1], &c, 1) != 1)
			_exit(1);
		pause();
	}
	if (read(pipefd[0], &c, 1) != 1)
		fail("the child died");
	r = walk(pid, BASE);
	if (r.status != PTW_MAPPED)
		fail("the child's page: %s", name(r.status));
	kill(pid, SIGKILL);
	waitpid(pid, NULL, 0);
	for (i = 0; i < 50; i++) {
		after = mem_free_kib();
		/* per-CPU page lists keep some; a held mm keeps all 128 MiB */
		if (before - after < 64 * 1024)
			return;
		usleep(100000);
	}
	fail("the child is gone but %ld MiB did not come back: is its mm still held?",
	     (before - after) >> 10);
}

int main(int argc, char **argv)
{
	static void (*const steps[])(void) = { step1, step2, step3, step4, step5 };

	fd = open("/dev/ptwalk", O_RDWR);
	if (fd < 0)
		fail("cannot open /dev/ptwalk: %s", strerror(errno));

	if (argc == 4 && !strcmp(argv[1], "walk")) {
		struct ptw_req r = walk(atoi(argv[2]), strtoull(argv[3], NULL, 16));

		print(&r);
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "demo")) {
		char *p = map_at(BASE, 2 * PAGE);
		struct ptw_req r;

		p[0] = 1;
		r = walk(0, BASE + 0x123);
		print(&r);
		printf("  pagemap says frame %#" PRIx64 "\n", pagemap_pfn(0, BASE));
		r = walk(0, BASE + PAGE);
		print(&r);
		r = walk(0, symbol("_stext") + 0x200000);
		print(&r);
		return 0;
	}
	if (argc != 2 || atoi(argv[1]) < 1 || atoi(argv[1]) > 5) {
		fprintf(stderr, "usage: ptcheck N | demo | walk PID VA\n");
		return 2;
	}
	steps[atoi(argv[1]) - 1]();
	return 0;
}
