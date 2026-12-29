// SPDX-License-Identifier: GPL-2.0
/* Chapter 15: signals, the stack, fork and userfaultfd. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/userfaultfd.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define PAGE 4096UL

static void die(const char *what)
{
	perror(what);
	exit(1);
}

static sigjmp_buf back;
static int got_sig, got_code;

static void handler(int sig, siginfo_t *si, void *ctx)
{
	got_sig = sig;
	got_code = si->si_code;
	siglongjmp(back, 1);
}

static void try_access(const char *what, volatile char *p, int write_it)
{
	const char *code = "";

	got_sig = 0;
	if (!sigsetjmp(back, 1)) {
		if (write_it)
			*p = 1;
		else
			(void)*p;
	}
	if (got_sig == SIGSEGV)
		code = got_code == SEGV_MAPERR ? "SEGV_MAPERR" : "SEGV_ACCERR";
	else if (got_sig == SIGBUS)
		code = got_code == BUS_ADRERR ? "BUS_ADRERR" : "other";
	printf("%-34s %s %s\n", what,
	       got_sig == SIGSEGV ? "SIGSEGV" :
	       got_sig == SIGBUS ? "SIGBUS " : "ok     ", code);
}

static void demo_signals(void)
{
	struct sigaction sa = { .sa_sigaction = handler,
				.sa_flags = SA_SIGINFO };
	int fd = open("/tmp/one", O_RDWR | O_CREAT | O_TRUNC, 0600);
	char *f, *ro;

	if (fd < 0 || write(fd, "hello", 5) != 5)
		die("file");
	sigaction(SIGSEGV, &sa, NULL);
	sigaction(SIGBUS, &sa, NULL);

	/* two pages of a file that is 5 bytes long */
	f = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	ro = mmap(NULL, PAGE, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (f == MAP_FAILED || ro == MAP_FAILED)
		die("mmap");

	try_access("no VMA (address 0)", (char *)0, 0);
	try_access("write to a read-only VMA", ro, 1);
	try_access("file mapping, byte 100", f + 100, 0);
	try_access("file mapping, second page", f + PAGE, 0);
}

static void print_stack(const char *when)
{
	char line[256];
	FILE *f = fopen("/proc/self/maps", "r");

	while (f && fgets(line, sizeof(line), f)) {
		unsigned long start, end;

		if (strstr(line, "[stack]") &&
		    sscanf(line, "%lx-%lx", &start, &end) == 2)
			printf("%-22s [stack] %4lu KiB\n", when,
			       (end - start) / 1024);
	}
	fclose(f);
}

static int deep(int n)
{
	volatile char frame[PAGE];

	frame[0] = n;
	return n ? deep(n - 1) + frame[0] : 0;
}

static void demo_stack(void)
{
	print_stack("at the start");
	deep(256);
	print_stack("after 1 MiB of calls");
}

static double now_us(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1e6 + t.tv_nsec / 1e3;
}

/* Average time of fork() (or vfork()) as seen by the parent. */
static double time_fork(int use_vfork)
{
	double sum = 0;

	for (int i = 0; i < 20; i++) {
		double t = now_us();
		pid_t pid = use_vfork ? vfork() : fork();

		if (pid == 0)
			_exit(0);
		if (pid < 0)
			die("fork");
		sum += now_us() - t;
		waitpid(pid, NULL, 0);
	}
	return sum / 20;
}

static void demo_fork(void)
{
	static const int mb[] = { 0, 64, 192 };

	for (int i = 0; i < 3; i++) {
		size_t len = mb[i] * (1UL << 20);
		char *p = NULL;

		if (len) {
			p = mmap(NULL, len, PROT_READ | PROT_WRITE,
				 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			if (p == MAP_FAILED)
				die("mmap");
			memset(p, 1, len);
		}
		printf("%3d MiB written:  fork %7.0f us   vfork %5.0f us\n",
		       mb[i], time_fork(0), time_fork(1));
		if (p)
			munmap(p, len);
	}
}

/* The thread that fills the missing pages of the registered range. */
static void *uffd_thread(void *arg)
{
	static char buf[PAGE];
	int uffd = (long)arg;

	for (int i = 0; i < 2; i++) {
		struct uffd_msg msg;
		struct uffdio_copy copy = { .src = (uintptr_t)buf,
					    .len = PAGE };

		if (read(uffd, &msg, sizeof(msg)) != sizeof(msg) ||
		    msg.event != UFFD_EVENT_PAGEFAULT)
			die("read uffd");
		copy.dst = msg.arg.pagefault.address & ~(PAGE - 1);
		snprintf(buf, sizeof(buf), "page %d, made by user space", i);
		if (ioctl(uffd, UFFDIO_COPY, &copy))
			die("UFFDIO_COPY");
	}
	return NULL;
}

static void demo_uffd(void)
{
	struct uffdio_api api = { .api = UFFD_API };
	struct uffdio_register reg = { .mode = UFFDIO_REGISTER_MODE_MISSING };
	int uffd = syscall(SYS_userfaultfd, O_CLOEXEC);
	pthread_t t;
	char *p;

	if (uffd < 0 || ioctl(uffd, UFFDIO_API, &api))
		die("userfaultfd");
	p = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE,
		 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	reg.range.start = (uintptr_t)p;
	reg.range.len = 2 * PAGE;
	if (p == MAP_FAILED || ioctl(uffd, UFFDIO_REGISTER, &reg))
		die("register");
	pthread_create(&t, NULL, uffd_thread, (void *)(long)uffd);
	printf("first page:  %s\n", p);
	printf("second page: %s\n", p + PAGE);
	pthread_join(t, NULL);
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "";

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (!strcmp(what, "signals"))
		demo_signals();
	else if (!strcmp(what, "stack"))
		demo_stack();
	else if (!strcmp(what, "fork"))
		demo_fork();
	else if (!strcmp(what, "uffd"))
		demo_uffd();
	else
		fprintf(stderr, "usage: faultdemo signals|stack|fork|uffd\n");
	return 0;
}
