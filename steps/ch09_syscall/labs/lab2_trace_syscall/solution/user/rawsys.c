// SPDX-License-Identifier: GPL-2.0
/* A system call without the C library: registers and one svc instruction. */
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

/* The kernel's own answer: a result, or -errno. */
static long raw_syscall3(long nr, long a0, long a1, long a2)
{
	register long x8 asm("x8") = nr;
	register long x0 asm("x0") = a0;
	register long x1 asm("x1") = a1;
	register long x2 asm("x2") = a2;

	asm volatile("svc #0"
		     : "+r" (x0)
		     : "r" (x8), "r" (x1), "r" (x2)
		     : "memory", "cc");
	return x0;
}

/* What the C library does with it: -1 and errno. */
static long my_syscall3(long nr, long a0, long a1, long a2)
{
	long ret = raw_syscall3(nr, a0, a1, a2);

	if ((unsigned long)ret >= (unsigned long)-4095) {
		errno = -ret;
		return -1;
	}
	return ret;
}

int main(void)
{
	static const char msg[] = "hello from svc\n";
	long r;

	r = raw_syscall3(SYS_write, 1, (long)msg, strlen(msg));
	printf("write returned %ld\n", r);
	printf("getpid matches: %d\n",
	       raw_syscall3(SYS_getpid, 0, 0, 0) == getpid());
	printf("raw close(-1): %ld\n", raw_syscall3(SYS_close, -1, 0, 0));
	errno = 0;
	r = my_syscall3(SYS_close, -1, 0, 0);
	printf("wrapped close(-1): %ld errno %d\n", r, errno);
	printf("raw syscall 1000: %ld\n", raw_syscall3(1000, 0, 0, 0));
	return 0;
}
