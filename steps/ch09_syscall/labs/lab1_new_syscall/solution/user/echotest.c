// SPDX-License-Identifier: GPL-2.0
/* Tests lkd_echo(2). Usage: echotest <step>. Do not change. */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define NR_LKD_ECHO	470
#define UPPER		1ULL

/* The test has its own copies of the ABI, so that it builds against any kernel. */
struct args_v0 {
	uint64_t flags, src, dst;
	uint32_t src_len, dst_len;
};

struct args_v1 {
	uint64_t flags, src, dst;
	uint32_t src_len, dst_len;
	uint64_t repeat;
};

static int failed;
static char *page;		/* one mapped page, followed by a hole */
static long psize;

static long echo(const void *args, size_t size)
{
	long ret = syscall(NR_LKD_ECHO, args, size);

	return ret < 0 ? -errno : ret;
}

static const char *show(long v)
{
	static char buf[2][48];
	static int i;

	i = !i;
	if (v < 0)
		snprintf(buf[i], sizeof(buf[i]), "error %ld (%s)", -v, strerror(-v));
	else
		snprintf(buf[i], sizeof(buf[i]), "%ld", v);
	return buf[i];
}

static void expect(const char *what, long got, long want)
{
	if (got == want)
		return;
	printf("    %s: expected %s, got %s\n", what, show(want), show(got));
	failed = 1;
}

static void expect_mem(const char *what, const char *got, const char *want, size_t n)
{
	if (!memcmp(got, want, n))
		return;
	printf("    %s: expected \"%.*s\", got \"%.*s\"\n", what, (int)n, want,
	       (int)n, got);
	failed = 1;
}

/* Put a copy of an object so that it ends where the mapped page ends. */
static void *at_end(const void *obj, size_t size)
{
	return memcpy(page + psize - size, obj, size);
}

static void step2(void)
{
	union {
		struct args_v0 a;
		unsigned char raw[8192];
	} u;

	memset(&u, 0, sizeof(u));
	expect("NULL pointer, size 32", echo(NULL, 32), -EFAULT);
	expect("size 0", echo(&u, 0), -EINVAL);
	expect("size 8", echo(&u, 8), -EINVAL);
	expect("size 31", echo(&u, 31), -EINVAL);
	expect("size 4097 (more than a page)", echo(&u, psize + 1), -E2BIG);
	expect("size SIZE_MAX", echo(&u, SIZE_MAX), -E2BIG);
	expect("empty request, size 32", echo(&u, 32), 0);
	expect("bigger struct, new bytes are zero (size 48)", echo(&u, 48), 0);
	u.raw[40] = 1;
	expect("bigger struct, unknown field is set (size 48)", echo(&u, 48), -E2BIG);
	u.raw[40] = 0;
	u.raw[psize - 1] = 1;
	expect("size 4096, last byte set", echo(&u, psize), -E2BIG);
	u.raw[psize - 1] = 0;
	u.a.flags = 2;
	expect("unknown flag 0x2", echo(&u, 32), -EINVAL);
	u.a.flags = 1ULL << 63;
	expect("unknown flag 1<<63", echo(&u, 32), -EINVAL);
	u.a.flags = 0;
	expect("struct of 32 bytes right before unmapped memory",
	       echo(at_end(&u, 32), 32), 0);
	expect("size 40, but only 32 bytes are mapped",
	       echo(page + psize - 32, 40), -EFAULT);
}

static void step3(void)
{
	static char in[8192], out[8192];
	struct args_v0 a = { .src = (uintptr_t)in, .dst = (uintptr_t)out,
			     .src_len = 5, .dst_len = 64 };
	char *ro;

	memcpy(in, "hello", 5);
	memset(out, '#', sizeof(out));
	expect("echo of 5 bytes", echo(&a, sizeof(a)), 5);
	expect_mem("output", out, "hello##", 7);
	a.flags = UPPER;
	expect("echo with UPPER", echo(&a, sizeof(a)), 5);
	expect_mem("output with UPPER", out, "HELLO##", 7);
	a.flags = 0;

	memset(out, '#', sizeof(out));
	a.dst_len = 4;
	expect("output buffer too small", echo(&a, sizeof(a)), -ENOSPC);
	expect_mem("output after ENOSPC", out, "#####", 5);

	a.dst_len = sizeof(out);
	a.src_len = 4096;
	expect("src_len 4096", echo(&a, sizeof(a)), 4096);
	a.src_len = 4097;
	expect("src_len 4097", echo(&a, sizeof(a)), -EINVAL);
	a.src_len = 0xffffffff;
	expect("src_len 0xffffffff", echo(&a, sizeof(a)), -EINVAL);

	a.src_len = 5;
	a.src = 0;
	expect("src is NULL", echo(&a, sizeof(a)), -EFAULT);
	a.src = 0xffff800080000000ULL;
	expect("src is a kernel address", echo(&a, sizeof(a)), -EFAULT);
	a.src = (uintptr_t)(page + psize - 2);
	expect("src runs into unmapped memory", echo(&a, sizeof(a)), -EFAULT);
	a.src = (uintptr_t)in;
	a.dst = 0xffff800080000000ULL;
	expect("dst is a kernel address", echo(&a, sizeof(a)), -EFAULT);
	ro = mmap(NULL, psize, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	a.dst = (uintptr_t)ro;
	expect("dst is read-only", echo(&a, sizeof(a)), -EFAULT);
}

static void step4(void)
{
	static char out[256];
	struct args_v1 a = { .src = (uintptr_t)"hello", .dst = (uintptr_t)out,
			     .src_len = 5, .dst_len = sizeof(out), .repeat = 3 };
	struct args_v0 old = { .src = (uintptr_t)"hello", .dst = (uintptr_t)out,
			       .src_len = 5, .dst_len = sizeof(out) };

	expect("repeat = 3", echo(&a, sizeof(a)), 15);
	expect_mem("output with repeat = 3", out, "hellohellohello", 15);
	a.repeat = 0;
	expect("repeat = 0 means once", echo(&a, sizeof(a)), 5);
	a.repeat = 16;
	expect("repeat = 16", echo(&a, sizeof(a)), 80);
	a.repeat = 17;
	expect("repeat = 17", echo(&a, sizeof(a)), -EINVAL);
	a.repeat = 1ULL << 62;
	expect("repeat = 1<<62", echo(&a, sizeof(a)), -EINVAL);
	a.repeat = 3;
	a.dst_len = 14;
	expect("14 bytes of room for 3 x 5", echo(&a, sizeof(a)), -ENOSPC);
	/* An old program: 32 bytes, and whatever follows is not part of the struct. */
	expect("old program, 32-byte struct at the end of a page",
	       echo(at_end(&old, sizeof(old)), sizeof(old)), 5);
}

int main(int argc, char **argv)
{
	int step = argc > 1 ? atoi(argv[1]) : 0;

	psize = sysconf(_SC_PAGESIZE);
	page = mmap(NULL, 2 * psize, PROT_READ | PROT_WRITE,
		    MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (page == MAP_FAILED || munmap(page + psize, psize)) {
		perror("mmap");
		return 1;
	}

	switch (step) {
	case 1:
		if (echo(NULL, 0) == -ENOSYS) {
			printf("    lkd_echo(NULL, 0): error 38 (ENOSYS): the kernel has no system call 470\n");
			failed = 1;
		}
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
	default:
		fprintf(stderr, "usage: echotest 1|2|3|4\n");
		return 2;
	}
	return failed;
}
