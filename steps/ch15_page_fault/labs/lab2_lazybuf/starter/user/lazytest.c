// SPDX-License-Identifier: GPL-2.0
/* Lab 15/2: tests for /dev/lazybuf. usage: lazytest STEP */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../lazybuf.h"

#define PAGE 4096UL
#define SIZE (LAZY_PAGES * PAGE)
#define MAX_PARAM "/sys/module/lazybuf/parameters/max_pages"
#define ROUNDS 20000

#define CHECK(cond, ...)				\
	do {						\
		if (!(cond)) {				\
			printf("    " __VA_ARGS__);	\
			printf("\n");			\
			exit(1);			\
		}					\
	} while (0)

static int open_dev(void)
{
	int fd = open("/dev/lazybuf", O_RDWR);

	CHECK(fd >= 0, "open /dev/lazybuf: %s", strerror(errno));
	return fd;
}

static char *map(int fd, size_t len)
{
	char *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

	CHECK(p != MAP_FAILED, "mmap %zu bytes: %s", len, strerror(errno));
	return p;
}

static struct lazy_stat stats(int fd)
{
	struct lazy_stat st;

	CHECK(!ioctl(fd, LAZY_STAT, &st), "LAZY_STAT: %s", strerror(errno));
	return st;
}

static __u64 collect(int fd)
{
	__u64 bits = 0;

	CHECK(!ioctl(fd, LAZY_COLLECT, &bits), "LAZY_COLLECT: %s",
	      strerror(errno));
	return bits;
}

/* Touches one byte in a child. Returns the signal that killed it, or 0. */
static int touch(volatile char *p, int write_it)
{
	int status;
	pid_t pid;

	fflush(stdout);
	pid = fork();
	CHECK(pid >= 0, "fork: %s", strerror(errno));
	if (!pid) {
		alarm(10);	/* a fault that is never resolved repeats */
		if (write_it)
			*p = 1;
		else
			(void)*p;
		_exit(0);
	}
	CHECK(waitpid(pid, &status, 0) == pid, "waitpid: %s", strerror(errno));
	return WIFSIGNALED(status) ? WTERMSIG(status) : 0;
}

static const char *signame(int sig)
{
	if (sig == SIGALRM)
		return "the access never finished (the fault repeats)";
	return sig ? strsignal(sig) : "no signal";
}

static void set_max(unsigned int n)
{
	FILE *f = fopen(MAX_PARAM, "w");

	CHECK(f, MAX_PARAM ": %s", strerror(errno));
	fprintf(f, "%u\n", n);
	fclose(f);
}

static void step1(void)
{
	int fd = open_dev(), sig;
	char *a = map(fd, SIZE);
	char *b, *p;

	CHECK(stats(fd).allocated == 0,
	      "after mmap, before any access: %u pages allocated, expected 0",
	      stats(fd).allocated);
	sig = touch(a, 1);
	CHECK(!sig, "writing page 0: %s", signame(sig));

	a[0] = 'x';
	a[7 * PAGE] = 'y';
	CHECK(a[63 * PAGE] == 0, "a new page is not zeroed");
	CHECK(stats(fd).allocated == 3,
	      "touched pages 0, 7 and 63: %u pages allocated, expected 3",
	      stats(fd).allocated);

	b = map(open_dev(), SIZE);
	CHECK(b[0] == 'x' && b[7 * PAGE] == 'y',
	      "a second mapping does not see the same pages");
	for (int i = 0; i < 200; i++) {
		p = map(fd, SIZE);
		CHECK(p[0] == 'x', "data lost after %d times mmap/munmap", i);
		CHECK(!munmap(p, SIZE), "munmap");
	}

	p = mmap(NULL, PAGE, PROT_READ, MAP_PRIVATE, fd, 0);
	CHECK(p == MAP_FAILED && errno == EINVAL,
	      "a private mapping should fail with EINVAL");
}

static void step2(void)
{
	int fd = open_dev(), zero, sig;
	char *p = map(fd, SIZE + 2 * PAGE);
	unsigned int have;
	ssize_t n;

	sig = touch(p + SIZE, 0);
	CHECK(sig == SIGBUS,
	      "reading behind the 64 pages: %s, expected SIGBUS", signame(sig));

	p[0] = 'x';
	have = stats(fd).allocated;
	set_max(have);
	sig = touch(p + 20 * PAGE, 1);
	CHECK(sig == SIGBUS, "new page over the limit: %s, expected SIGBUS",
	      signame(sig));
	CHECK(stats(fd).allocated == have, "a page over the limit was kept");
	CHECK(!touch(p, 1), "an existing page must still work at the limit");

	/* the kernel writes to that address: an error code, not a signal */
	zero = open("/dev/zero", O_RDONLY);
	n = read(zero, p + 20 * PAGE, 8);
	CHECK(n == -1 && errno == EFAULT,
	      "read() into that page returned %zd (%s), expected EFAULT",
	      n, strerror(errno));

	set_max(LAZY_PAGES);
	CHECK(!touch(p + 20 * PAGE, 1), "the page fails after raising the limit");

	CHECK(!munmap(p, PAGE), "munmap");
	sig = touch(p, 0);
	CHECK(sig == SIGSEGV, "reading an unmapped address: %s", signame(sig));
}

static void step3(void)
{
	int fd = open_dev();
	char *p = map(fd, SIZE);
	__u64 bits;

	collect(fd);
	(void)*(volatile char *)(p + 2 * PAGE);
	p[1 * PAGE] = 1;
	(void)*(volatile char *)(p + 3 * PAGE);
	p[3 * PAGE] = 1;		/* read first, then write */
	p[40 * PAGE] = 1;		/* write at once */

	bits = collect(fd);
	CHECK(bits == (1ULL << 1 | 1ULL << 3 | 1ULL << 40),
	      "wrote pages 1, 3, 40 and only read page 2: got %#llx",
	      (unsigned long long)bits);
}

/* One process writes all over the buffer while we collect and copy. */
static void stress(int fd, char *p)
{
	static char shadow[SIZE];
	int status, done = 0, collections = 0;
	__u64 bits;
	pid_t pid;

	collect(fd);
	memcpy(shadow, p, SIZE);
	fflush(stdout);
	pid = fork();
	CHECK(pid >= 0, "fork: %s", strerror(errno));
	if (!pid) {
		unsigned int seed = 1;

		alarm(30);
		for (int i = 0; i < ROUNDS; i++) {
			unsigned int page = rand_r(&seed) % 8;

			(*(volatile int *)(p + page * PAGE + 64))++;
			if (i % 16 == 0)
				usleep(1);
		}
		_exit(0);
	}
	while (!done) {
		done = waitpid(pid, &status, WNOHANG) == pid;
		bits = collect(fd);	/* once more after the writer is gone */
		for (int i = 0; i < LAZY_PAGES; i++)
			if (bits & 1ULL << i)
				memcpy(shadow + i * PAGE, p + i * PAGE, PAGE);
		collections++;
	}
	CHECK(WIFEXITED(status) && !WEXITSTATUS(status), "the writer failed");
	CHECK(collections > 1, "the writer finished before we could collect");
	for (int i = 0; i < LAZY_PAGES; i++)
		CHECK(!memcmp(shadow + i * PAGE, p + i * PAGE, PAGE),
		      "page %d changed but was never reported again", i);
}

static void step4(void)
{
	int fd = open_dev();
	char *a = map(fd, SIZE), *b = map(open_dev(), SIZE);
	__u64 bits;

	collect(fd);
	a[5 * PAGE] = 1;
	b[6 * PAGE] = 1;
	bits = collect(fd);
	CHECK(bits == (1ULL << 5 | 1ULL << 6), "first round: got %#llx",
	      (unsigned long long)bits);
	bits = collect(fd);
	CHECK(!bits, "nothing written since: got %#llx",
	      (unsigned long long)bits);

	a[5 * PAGE] = 2;		/* the same page again */
	a[6 * PAGE] = 2;		/* written through b before */
	bits = collect(fd);
	CHECK(bits == (1ULL << 5 | 1ULL << 6),
	      "writing pages 5 and 6 again: got %#llx",
	      (unsigned long long)bits);
	CHECK(a[5 * PAGE] == 2 && b[6 * PAGE] == 2, "data lost");

	stress(fd, a);
}

int main(int argc, char **argv)
{
	int step = argc > 1 ? atoi(argv[1]) : 0;

	alarm(40);	/* never hang the test run */

	switch (step) {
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
	default:
		fprintf(stderr, "usage: lazytest 1|2|3|4\n");
		return 2;
	}
	return 0;
}
