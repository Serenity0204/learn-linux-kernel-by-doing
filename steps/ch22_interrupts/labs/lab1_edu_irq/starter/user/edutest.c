// SPDX-License-Identifier: GPL-2.0
/* edutest: tests /dev/edu0 and /dev/edu1. Usage: edutest wait|parallel|unbind */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define SLOW	1000000000u	/* the card needs a while for this; n! is 0 */

static void fail(const char *fmt, const char *what, long expected, long got)
{
	printf("    ");
	printf(fmt, what, expected, got);
	printf("\n");
	exit(1);
}

static unsigned int fact(unsigned int n)
{
	unsigned int r = 1;

	if (n > 33)
		return 0;
	while (n > 1)
		r *= n--;
	return r;
}

static int dev_open(int card)
{
	char path[32];
	int fd;

	snprintf(path, sizeof(path), "/dev/edu%d", card);
	fd = open(path, O_RDWR);
	if (fd < 0)
		fail("open %s failed (errno %3$ld)", path, 0, errno);
	return fd;
}

/* Returns 0 or the errno. */
static int ask(int fd, unsigned int n)
{
	char text[16];
	int len = snprintf(text, sizeof(text), "%u\n", n);

	return write(fd, text, len) == len ? 0 : errno;
}

static int answer(int fd, unsigned int *result)
{
	char text[16] = "";
	int len = read(fd, text, sizeof(text) - 1);

	if (len <= 0)
		return len ? errno : ENODATA;
	*result = strtoul(text, NULL, 10);
	return 0;
}

static void compute(int card, unsigned int n)
{
	int fd = dev_open(card), err;
	unsigned int r = 0;
	char what[40];

	snprintf(what, sizeof(what), "edu%d, %u!", card, n);
	err = ask(fd, n);
	if (err)
		fail("%s: write: expected errno %ld, got %ld", what, 0, err);
	err = answer(fd, &r);
	if (err)
		fail("%s: read: expected errno %ld, got %ld", what, 0, err);
	if (r != fact(n))
		fail("%s: expected %ld, got %ld", what, fact(n), r);
	close(fd);
}

static char state(pid_t pid)
{
	char path[32], line[256] = "";
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f)
		return '?';
	if (!fgets(line, sizeof(line), f))
		line[0] = 0;
	fclose(f);
	return strrchr(line, ')') ? strrchr(line, ')')[2] : '?';
}

/*
 * A child that asks for n! and expects expected_errno (or the right result).
 * It returns when the child has started and has gone to sleep.
 */
static pid_t spawn(int card, unsigned int n, int expected_errno, const char *who)
{
	int p[2], i;
	pid_t pid;
	char c;

	if (pipe(p))
		exit(1);
	fflush(stdout);
	pid = fork();
	if (pid == 0) {
		int fd = dev_open(card), err;
		unsigned int r = 0;

		alarm(30);
		if (write(p[1], "x", 1) != 1)
			exit(1);
		err = ask(fd, n);
		if (!err)
			err = answer(fd, &r);
		if (err != expected_errno)
			fail("%s: expected errno %ld, got %ld", who, expected_errno, err);
		if (!err && r != fact(n))
			fail("%s: expected %ld, got %ld", who, fact(n), r);
		exit(0);
	}
	if (read(p[0], &c, 1) != 1)
		exit(1);
	for (i = 0; i < 200 && state(pid) != 'S'; i++)
		usleep(1000);
	close(p[0]);
	close(p[1]);
	return pid;
}

static void reap(pid_t pid, const char *who)
{
	int status;

	waitpid(pid, &status, 0);
	if (WIFSIGNALED(status))
		fail("%s: still asleep after 30 s%.0ld%.0ld", who, 0, 0);
	if (WEXITSTATUS(status))
		exit(1);
}

static void test_wait(void)
{
	pid_t pid;
	char s;

	compute(0, 5);
	compute(0, 10);
	compute(1, 12);

	pid = spawn(0, SLOW, 0, "slow reader");
	usleep(50000);
	s = state(pid);
	if (s != 'S')
		fail("%s: should sleep while the card computes (S=%ld), state is '%c'",
		     "slow reader", 'S', s);
	reap(pid, "slow reader");
}

static void test_parallel(void)
{
	pid_t a, b, kids[8];
	int i, j;

	/* two users of one card: the second one has to wait its turn */
	a = spawn(0, SLOW, 0, "first user of edu0");
	b = spawn(0, 5, 0, "second user of edu0");
	/* the other card must not care */
	compute(1, 7);
	if (waitpid(a, NULL, WNOHANG))
		fail("%s: finished before edu1 answered%.0ld%.0ld", "edu0", 0, 0);
	reap(a, "first user of edu0");
	reap(b, "second user of edu0");

	for (i = 0; i < 8; i++) {
		fflush(stdout);
		kids[i] = fork();
		if (kids[i] == 0) {
			alarm(30);
			for (j = 0; j < 50; j++)
				compute(i % 2, 1 + (i + j) % 12);
			exit(0);
		}
	}
	for (i = 0; i < 8; i++)
		reap(kids[i], "one of 8 parallel users");
}

/* The PCI address of the card behind /dev/edu0. */
static void bdf_of_edu0(char *bdf, size_t size)
{
	char link[256];
	ssize_t n = readlink("/sys/class/misc/edu0/device", link, sizeof(link) - 1);

	if (n < 0)
		fail("%s: no sysfs device (errno %3$ld)", "edu0", 0, errno);
	link[n] = 0;
	snprintf(bdf, size, "%s", strrchr(link, '/') + 1);
}

static void sysfs_write(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY);

	if (fd < 0 || write(fd, text, strlen(text)) < 0)
		fail("writing %s failed (errno %3$ld)", path, 0, errno);
	close(fd);
}

static void test_unbind(void)
{
	char bdf[32];
	pid_t reader, writer;
	int fd, err;

	bdf_of_edu0(bdf, sizeof(bdf));
	fd = dev_open(0);
	reader = spawn(0, 4000000000u, ENODEV, "reader asleep in read()");
	writer = spawn(0, 5, ENODEV, "writer waiting for the card");

	alarm(40);
	sysfs_write("/sys/bus/pci/drivers/edufact/unbind", bdf);
	reap(reader, "reader asleep in read()");
	reap(writer, "writer waiting for the card");

	err = ask(fd, 5);
	if (err != ENODEV)
		fail("%s: write after unbind: expected errno %ld, got %ld",
		     "old file", ENODEV, err);
	close(fd);
	sysfs_write("/sys/bus/pci/drivers/edufact/bind", bdf);
	compute(0, 6);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "wait"))
		test_wait();
	else if (argc == 2 && !strcmp(argv[1], "parallel"))
		test_parallel();
	else if (argc == 2 && !strcmp(argv[1], "unbind"))
		test_unbind();
	else
		return 2;
	return 0;
}
