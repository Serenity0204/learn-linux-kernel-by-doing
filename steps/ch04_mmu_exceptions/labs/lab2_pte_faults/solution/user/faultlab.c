// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 04/2 test program. Your code is in ../decode.c.
 *   faultlab N      run the test of step N
 *   faultlab show   print the PTEs of a few pages and the faults
 */
#include <fcntl.h>
#include <inttypes.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "decode.c"
#include "ptread.h"

#define PAGE 4096UL
#define BASE 0x200000000000UL	/* nothing else is mapped near here */

static int fd;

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

static uint64_t read_pte(int pid, const void *va)
{
	struct ptread_req r = { .va = (uintptr_t)va, .pid = pid ? pid : getpid() };

	if (ioctl(fd, PTREAD_IOC_GET, &r))
		fail("cannot read the PTE of %p", va);
	return r.pte;
}

static uint64_t pagemap(const void *va)
{
	uint64_t e = 0;
	int f = open("/proc/self/pagemap", O_RDONLY);

	if (f < 0 || pread(f, &e, 8, (uintptr_t)va / PAGE * 8) != 8)
		fail("cannot read pagemap");
	close(f);
	return e;
}

static char *map_at(uint64_t va, size_t len, int prot)
{
	char *p = mmap((void *)va, len, prot,
		       MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE,
		       -1, 0);

	if (p == MAP_FAILED)
		fail("mmap at %#" PRIx64, va);
	return p;
}

#define SAME(field, want) do {						\
	if ((long long)b.field != (long long)(want))			\
		fail("pte %#" PRIx64 ": " #field " should be %lld, got %lld", \
		     v, (long long)(want), (long long)b.field);		\
} while (0)

static void vector(uint64_t v, const struct pte_bits w)
{
	struct pte_bits b;

	decode_pte(v, &b);
	SAME(valid, w.valid);
	SAME(user, w.user);
	SAME(rdonly, w.rdonly);
	SAME(af, w.af);
	SAME(ng, w.ng);
	SAME(sh, w.sh);
	SAME(attrindx, w.attrindx);
	SAME(write, w.write);
	SAME(dirty, w.dirty);
	SAME(pxn, w.pxn);
	SAME(uxn, w.uxn);
	SAME(pfn, w.pfn);
}

static void real_page(const void *p, int rdonly, int write, int uxn,
		      const char *what)
{
	uint64_t v = read_pte(0, p);
	struct pte_bits b;

	decode_pte(v, &b);
	if (!b.valid || !b.user || !b.ng || !b.af || !b.pxn || b.sh != 3)
		fail("%s: pte %#" PRIx64 " must have valid, user, ng, af, pxn set and sh 3",
		     what, v);
	SAME(rdonly, rdonly);
	SAME(write, write);
	SAME(uxn, uxn);
	SAME(pfn, pagemap(p) & ((1ULL << 55) - 1));
}

static void step1(void)
{
	char *p = map_at(BASE, PAGE, PROT_READ | PROT_WRITE);
	char *ro = map_at(BASE + PAGE, PAGE, PROT_READ);

	/*	      valid user ro af ng sh idx wr dirty pxn uxn pfn */
	vector(0x00e80000480edf43, (struct pte_bits)
		{ 1, 1, 0, 1, 1, 3, 0, 1, 1, 1, 1, 0x480ed });
	vector(0x002000004127efc3, (struct pte_bits)
		{ 1, 1, 1, 1, 1, 3, 0, 0, 0, 1, 0, 0x4127e });
	vector(0x00c0000040400781, (struct pte_bits)
		{ 1, 0, 1, 1, 0, 3, 0, 0, 1, 0, 1, 0x40400 });
	vector(0x0068000009000707, (struct pte_bits)
		{ 1, 0, 0, 1, 0, 3, 1, 1, 0, 1, 1, 0x09000 });
	vector(0x0060fffffffff812, (struct pte_bits)
		{ 0, 0, 0, 0, 1, 0, 4, 0, 0, 1, 1, 0xfffffffffULL });

	p[0] = 1;
	real_page(p, 0, 1, 1, "a written anonymous page");
	real_page((void *)step1, 1, 0, 0, "a page of code");
	(void)*(volatile char *)ro;
	real_page(ro, 1, 0, 1, "a read-only data page");
}

static int measured[9][5];

static void row(int n, int pid, const void *p, uint64_t *frame)
{
	uint64_t v = read_pte(pid, p);
	struct pte_bits b;

	decode_pte(v, &b);
	measured[n][0] = b.write;
	measured[n][1] = b.rdonly;
	measured[n][2] = b.dirty;
	measured[n][3] = b.af;
	measured[n][4] = *frame == b.pfn;
	*frame = b.pfn;
}

static void experiment(void)
{
	char *p = map_at(BASE, PAGE, PROT_READ | PROT_WRITE);
	int up[2], down[2], pid, f;
	uint64_t frame = 0, parent;
	char c;

	(void)*(volatile char *)p;
	row(0, 0, p, &frame);
	p[0] = 1;
	row(1, 0, p, &frame);
	mprotect(p, PAGE, PROT_READ);
	row(2, 0, p, &frame);
	mprotect(p, PAGE, PROT_READ | PROT_WRITE);
	row(3, 0, p, &frame);
	f = open("/proc/self/clear_refs", O_WRONLY);
	if (f < 0 || write(f, "1", 1) != 1)
		fail("cannot write clear_refs");
	close(f);
	row(4, 0, p, &frame);
	(void)*(volatile char *)p;
	row(5, 0, p, &frame);

	if (pipe(up) || pipe(down))
		fail("pipe");
	fflush(stdout);
	pid = fork();
	if (!pid) {
		close(down[1]);
		if (read(down[0], &c, 1) != 1)
			_exit(1);
		p[0] = 2;
		if (write(up[1], &c, 1) != 1 || read(down[0], &c, 1) < 0)
			_exit(1);
		_exit(0);
	}
	row(6, 0, p, &frame);
	parent = frame;
	if (write(down[1], &c, 1) != 1 || read(up[0], &c, 1) != 1)
		fail("the child died");
	row(7, pid, p, &frame);
	close(down[1]);
	waitpid(pid, NULL, 0);
	p[0] = 3;
	frame = parent;
	row(8, 0, p, &frame);
	munmap(p, PAGE);
}

static void step2(void)
{
	static const char *const col[] = { "write", "rdonly", "dirty", "af",
					   "same_frame" };
	int i, j, wrong = 0;

	experiment();
	for (i = 0; i < 9; i++) {
		const int *want = (const int *)&predictions[i];

		for (j = 0; j < 5; j++) {
			if (want[j] == -1)
				fail("row %d: %s is not filled in", i, col[j]);
			if (want[j] != measured[i][j]) {
				printf("    row %d: you say %s = %d, the PTE says %d\n",
				       i, col[j], want[j], measured[i][j]);
				wrong++;
			}
		}
	}
	if (wrong)
		exit(1);
}

#define ESR_SAME(field, want) do {					\
	if ((long long)e.field != (long long)(want))			\
		fail("esr %#" PRIx64 ": " #field " should be %lld, got %lld", \
		     v, (long long)(want), (long long)e.field);		\
} while (0)

static void step3(void)
{
	static const struct {
		uint64_t esr;
		struct esr_info w;	/* ec, il, iss, type, level, wnr */
	} t[] = {
		{ 0x9200004f, { 0x24, 1, 0x4f, FAULT_PERMISSION, 3, 1 } },
		{ 0x92000007, { 0x24, 1, 0x07, FAULT_TRANSLATION, 3, 0 } },
		{ 0x92000046, { 0x24, 1, 0x46, FAULT_TRANSLATION, 2, 1 } },
		{ 0x92000004, { 0x24, 1, 0x04, FAULT_TRANSLATION, 0, 0 } },
		{ 0x96000045, { 0x25, 1, 0x45, FAULT_TRANSLATION, 1, 1 } },
		{ 0x9600014b, { 0x25, 1, 0x14b, FAULT_ACCESS_FLAG, 3, 1 } },
		{ 0x8200000f, { 0x20, 1, 0x0f, FAULT_PERMISSION, 3, -1 } },
		{ 0x86000005, { 0x21, 1, 0x05, FAULT_TRANSLATION, 1, -1 } },
		{ 0x92000021, { 0x24, 1, 0x21, FAULT_OTHER, -1, 0 } },
		{ 0x56000000, { 0x15, 1, 0x00, FAULT_OTHER, -1, -1 } },
		{ 0xf2000800, { 0x3c, 1, 0x800, FAULT_OTHER, -1, -1 } },
	};
	unsigned int i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		uint64_t v = t[i].esr;
		struct esr_info e;

		decode_esr(v, &e);
		ESR_SAME(ec, t[i].w.ec);
		ESR_SAME(il, t[i].w.il);
		ESR_SAME(iss, t[i].w.iss);
		ESR_SAME(type, t[i].w.type);
		ESR_SAME(level, t[i].w.level);
		ESR_SAME(wnr, t[i].w.wnr);
	}
}

/* what one fault left behind */
static struct {
	uint64_t esr, far, addr;
	int code, found;
} last;
static sigjmp_buf back;

static void on_segv(int sig, siginfo_t *si, void *uc)
{
	last.code = si->si_code;
	last.addr = (uintptr_t)si->si_addr;
	last.found = !get_fault_regs(uc, &last.esr, &last.far);
	siglongjmp(back, 1);
}

static void catch_segv(void)
{
	static char stack[64 * 1024];
	stack_t ss = { .ss_sp = stack, .ss_size = sizeof(stack) };
	struct sigaction sa = { .sa_sigaction = on_segv,
				.sa_flags = SA_SIGINFO | SA_ONSTACK };

	sigaltstack(&ss, NULL);
	sigaction(SIGSEGV, &sa, NULL);
}

static void step4(void)
{
	char *p = map_at(BASE, PAGE, PROT_READ);
	volatile uint64_t where = (uintptr_t)p + 0x123;

	catch_segv();
	if (!sigsetjmp(back, 1)) {
		*(volatile char *)where = 1;
		fail("the write to a read-only page did not fault");
	}
	if (!last.found)
		fail("get_fault_regs() found no ESR record");
	if (last.far != where || last.far != last.addr)
		fail("FAR should be %#" PRIx64 ", got %#" PRIx64, where, last.far);
	if ((last.esr >> 26) != 0x24)
		fail("esr %#" PRIx64 " is not a data abort from EL0", last.esr);
}

static void one_fault(enum trigger which, int print)
{
	static const struct {
		const char *name;
		unsigned int ec;
		enum fault_type type;
		int level, wnr, code;
	} want[T_COUNT] = {
		{ "T_WRITE_READONLY", 0x24, FAULT_PERMISSION, 3, 1, SEGV_ACCERR },
		{ "T_EXEC_NOEXEC", 0x20, FAULT_PERMISSION, 3, -1, SEGV_ACCERR },
		{ "T_READ_PRESENT_PAGE", 0x24, FAULT_TRANSLATION, 3, 0, SEGV_ACCERR },
		{ "T_WRITE_NOWHERE", 0x24, FAULT_TRANSLATION, 0, 1, SEGV_MAPERR },
		{ "T_READ_LEVEL2", 0x24, FAULT_TRANSLATION, 2, 0, SEGV_MAPERR },
		{ "T_READ_KERNEL", 0x24, FAULT_TRANSLATION, 0, 0, SEGV_MAPERR },
	};
	char *p = map_at(BASE, PAGE, PROT_READ | PROT_WRITE);
	struct esr_info e;

	p[0] = 1;
	catch_segv();
	memset(&last, 0, sizeof(last));
	if (!sigsetjmp(back, 1)) {
		trigger_fault(which, p);
		fail("%s: no fault happened", want[which].name);
	}
	if (!last.found)
		fail("%s: no ESR record", want[which].name);
	decode_esr(last.esr, &e);
	if (print)
		printf("%-20s esr %#010" PRIx64 "  ec %#04x  %-11s L%-2d wnr %2d  far %#018" PRIx64 "  %s\n",
		       want[which].name, last.esr, e.ec,
		       e.type == FAULT_PERMISSION ? "permission" :
		       e.type == FAULT_TRANSLATION ? "translation" :
		       e.type == FAULT_ACCESS_FLAG ? "access-flag" : "other",
		       e.level, e.wnr, last.far,
		       last.code == SEGV_MAPERR ? "SEGV_MAPERR" : "SEGV_ACCERR");
	if (e.ec != want[which].ec || e.type != want[which].type ||
	    e.level != want[which].level || e.wnr != want[which].wnr ||
	    last.code != want[which].code)
		fail("%s: not the fault asked for: ec %#x type %d level %d wnr %d si_code %d",
		     want[which].name, e.ec, e.type, e.level, e.wnr, last.code);
	if (which == T_READ_PRESENT_PAGE && !(pagemap((void *)last.far) >> 63))
		fail("%s: pagemap does not call that page present", want[which].name);
	if (which == T_READ_KERNEL && last.far >> 48 != 0xffff)
		fail("%s: FAR %#" PRIx64 " is not a kernel address", want[which].name,
		     last.far);
	munmap(p, PAGE);
}

/* each fault in its own process: a fresh address space every time */
static void step5(int print)
{
	int i, status, bad = 0;

	for (i = 0; i < T_COUNT; i++) {
		int pid;

		fflush(stdout);
		pid = fork();
		if (!pid) {
			one_fault(i, print);
			exit(0);
		}
		waitpid(pid, &status, 0);
		if (WIFSIGNALED(status))
			printf("    fault %d: killed by signal %d\n", i, WTERMSIG(status));
		bad |= status != 0;
	}
	if (bad)
		exit(1);
}

static void show(void)
{
	static const char *const what[] = {
		"read only", "written", "PROT_READ", "read+write again",
		"clear_refs", "read again", "after fork", "child wrote",
		"parent wrote",
	};
	int i;

	experiment();
	printf("%-18s write rdonly dirty af same_frame\n", "after");
	for (i = 0; i < 9; i++)
		printf("%-18s %5d %6d %5d %2d %10d\n", what[i], measured[i][0],
		       measured[i][1], measured[i][2], measured[i][3],
		       measured[i][4]);
	step5(1);
}

int main(int argc, char **argv)
{
	int n = argc == 2 ? atoi(argv[1]) : 0;

	fd = open("/dev/ptread", O_RDWR);
	if (fd < 0)
		fail("cannot open /dev/ptread");
	if (argc == 2 && !strcmp(argv[1], "show")) {
		show();
		return 0;
	}
	switch (n) {
	case 1:
		step1();
		break;
	case 2:
		step2();
		break;
	case 3:
		step3();
		break;
	case 4:
		step4();
		break;
	case 5:
		step5(0);
		break;
	default:
		fprintf(stderr, "usage: faultlab 1..5 | show\n");
		return 2;
	}
	return 0;
}
