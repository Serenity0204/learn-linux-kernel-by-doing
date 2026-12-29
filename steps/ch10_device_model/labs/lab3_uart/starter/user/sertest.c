// SPDX-License-Identifier: GPL-2.0
/*
 * Tests of /dev/lkdser0 and /dev/lkdser1, which QEMU wires to each other.
 *   sertest block    read() sleeps, O_NONBLOCK and signals work
 *   sertest big      32 KiB go through without a byte lost or changed
 *   sertest unbind   sleeping readers get ENODEV when the driver leaves
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BIG (32 * 1024)

static void die(const char *msg)
{
	printf("    %s\n", msg);
	exit(1);
}

static void msleep(int ms)
{
	struct timespec t = { ms / 1000, ms % 1000 * 1000000L };

	nanosleep(&t, NULL);
}

static int xopen(const char *path, int flags)
{
	int fd = open(path, flags);

	if (fd < 0) {
		printf("    open %s: %s\n", path, strerror(errno));
		exit(1);
	}
	return fd;
}

/* throw away what earlier tests left in the ring */
static void drain(const char *path)
{
	int fd = xopen(path, O_RDONLY | O_NONBLOCK);
	char buf[256];

	msleep(200);
	while (read(fd, buf, sizeof(buf)) > 0)
		;
	close(fd);
}

/* the state letter of a process: S = sleeping, R = running */
static char state_of(pid_t pid)
{
	char path[64], buf[256], *p;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f || !fgets(buf, sizeof(buf), f))
		die("cannot read /proc/<pid>/stat");
	fclose(f);
	p = strrchr(buf, ')');
	return p ? p[2] : '?';
}

static void wait_asleep(pid_t pid)
{
	int i;

	for (i = 0; i < 100; i++, msleep(50))
		if (state_of(pid) == 'S')
			return;
	die("the reader of an empty port does not sleep in read()");
}

static void on_signal(int sig)
{
}

static void test_block(void)
{
	struct sigaction sa = { .sa_handler = on_signal };
	char buf[64];
	int in, out, status, n;
	pid_t pid;

	drain("/dev/lkdser1");
	in = xopen("/dev/lkdser1", O_RDONLY | O_NONBLOCK);
	if (read(in, buf, sizeof(buf)) != -1 || errno != EAGAIN)
		die("O_NONBLOCK read of an empty port: expected EAGAIN");
	close(in);

	/* a signal interrupts a sleeping read */
	pid = fork();
	if (!pid) {
		sigaction(SIGUSR1, &sa, NULL);
		in = xopen("/dev/lkdser1", O_RDONLY);
		n = read(in, buf, sizeof(buf));
		_exit(n == -1 && errno == EINTR ? 0 : 1);
	}
	wait_asleep(pid);
	kill(pid, SIGUSR1);
	waitpid(pid, &status, 0);
	if (!WIFEXITED(status) || WEXITSTATUS(status))
		die("a signal did not end read() with EINTR");

	/* data wakes a sleeping read, which returns what is there */
	pid = fork();
	if (!pid) {
		in = xopen("/dev/lkdser1", O_RDONLY);
		n = read(in, buf, sizeof(buf));
		_exit(n > 0 && buf[0] == 'p' ? 0 : 1);
	}
	wait_asleep(pid);
	out = xopen("/dev/lkdser0", O_WRONLY);
	if (write(out, "ping", 4) != 4)
		die("write of 4 bytes did not return 4");
	waitpid(pid, &status, 0);
	if (!WIFEXITED(status) || WEXITSTATUS(status))
		die("the sleeping reader did not get the data");
}

static void test_big(void)
{
	static unsigned char src[BIG], dst[BIG];
	int in, out, i, got = 0, n;

	drain("/dev/lkdser1");
	for (i = 0; i < BIG; i++)
		src[i] = i * 7 + i / 251;
	in = xopen("/dev/lkdser1", O_RDONLY);
	out = xopen("/dev/lkdser0", O_WRONLY);
	/* one write: it must sleep when the 4 KiB ring is full */
	n = write(out, src, BIG);
	if (n != BIG) {
		printf("    write of %d bytes returned %d\n", BIG, n);
		exit(1);
	}
	alarm(60);
	while (got < BIG) {
		n = read(in, dst + got, BIG - got);
		if (n <= 0)
			die("read failed");
		got += n;
	}
	for (i = 0; i < BIG; i++)
		if (src[i] != dst[i]) {
			printf("    byte %d: sent 0x%02x, received 0x%02x\n",
			       i, src[i], dst[i]);
			exit(1);
		}
}

static void test_unbind(void)
{
	const char *bdf = "0000:00:03.0";	/* /dev/lkdser1 */
	char buf[16];
	int fd, status, i;
	pid_t pid, killer;
	FILE *f;

	drain("/dev/lkdser1");
	fd = xopen("/dev/lkdser1", O_RDONLY);
	pid = fork();
	if (!pid) {
		int n = read(fd, buf, sizeof(buf));

		if (n == -1 && errno == ENODEV)
			_exit(0);
		printf("    the sleeping read returned %d (%s)\n", n,
		       n < 0 ? strerror(errno) : "data");
		fflush(stdout);
		_exit(1);
	}
	wait_asleep(pid);

	f = fopen("/sys/bus/pci/drivers/lkdser/unbind", "w");
	if (!f || fputs(bdf, f) < 0 || fclose(f))
		die("unbind failed");
	for (i = 0; i < 100; i++, msleep(100)) {
		killer = waitpid(pid, &status, WNOHANG);
		if (killer)
			break;
	}
	if (i == 100) {
		kill(pid, SIGKILL);
		die("unbind: the sleeping reader is still asleep after 10 s");
	}
	if (!WIFEXITED(status) || WEXITSTATUS(status))
		die("unbind: the sleeping reader expected ENODEV");
	if (read(fd, buf, sizeof(buf)) != -1 || errno != ENODEV)
		die("read on the old file after unbind: expected ENODEV");
	close(fd);	/* the last reference: the port is freed here */
}

int main(int argc, char **argv)
{
	const char *what = argc > 1 ? argv[1] : "";

	if (!strcmp(what, "block"))
		test_block();
	else if (!strcmp(what, "big"))
		test_big();
	else if (!strcmp(what, "unbind"))
		test_unbind();
	else
		die("usage: sertest block|big|unbind");
	return 0;
}
