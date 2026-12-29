// SPDX-License-Identifier: GPL-2.0
/* Drives /dev/reqq for test.sh. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int open_reqq(int flags)
{
	int fd = open("/dev/reqq", O_RDWR | flags);

	if (fd < 0) {
		perror("open /dev/reqq");
		exit(1);
	}
	return fd;
}

static void put(int fd, int i)
{
	char msg[32];
	int len = snprintf(msg, sizeof(msg), "message %d", i);

	if (write(fd, msg, len) != len) {
		printf("    write of message %d failed: %s\n", i, strerror(errno));
		exit(1);
	}
}

static void get(int fd, int i)
{
	char msg[32], want[32];
	int len = snprintf(want, sizeof(want), "message %d", i);
	int n = read(fd, msg, sizeof(msg));

	if (n != len || memcmp(msg, want, len)) {
		printf("    read: expected \"%s\", got %d bytes \"%.*s\"\n",
		       want, n, n > 0 ? n : 0, msg);
		exit(1);
	}
}

/* One message that fills data[] to its last byte, there and back. */
static void big(int fd)
{
	char msg[128], back[128];

	memset(msg, 'x', sizeof(msg));
	if (write(fd, msg, sizeof(msg)) != sizeof(msg) ||
	    read(fd, back, sizeof(back)) != sizeof(back) ||
	    memcmp(msg, back, sizeof(msg))) {
		printf("    a 128-byte message did not come back unchanged\n");
		exit(1);
	}
}

/* Wait up to ms for a child; its exit code, or -1 if it is still running. */
static int reap(pid_t pid, int ms)
{
	int status;

	for (; ms > 0; ms -= 100) {
		if (waitpid(pid, &status, WNOHANG) == pid)
			return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
		usleep(100000);
	}
	return -1;
}

/* The pool is empty: a blocking write must wait until a read() frees one. */
static int test_block(void)
{
	pid_t writer, reader;
	int code;

	writer = fork();
	if (!writer) {
		put(open_reqq(0), 4);
		exit(0);
	}
	code = reap(writer, 1000);
	if (code >= 0) {
		printf("    the 5th blocking write returned at once (exit %d); it should wait\n",
		       code);
		return 1;
	}
	reader = fork();
	if (!reader) {
		get(open_reqq(0), 0);
		exit(0);
	}
	code = reap(reader, 10000);
	if (code) {
		printf("    read() %s\n", code < 0 ?
		       "hangs while a writer waits: is a lock held across the allocation?" :
		       "failed");
		return 1;
	}
	code = reap(writer, 10000);
	if (code) {
		printf("    the writer %s after a read() freed an element\n",
		       code < 0 ? "still sleeps" : "failed");
		return 1;
	}
	return 0;
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";
	int n = argc > 2 ? atoi(argv[2]) : 0;
	int i, fd;

	setvbuf(stdout, NULL, _IONBF, 0);
	if (!strcmp(cmd, "block"))
		return test_block();
	fd = open_reqq(!strcmp(cmd, "fill") ? O_NONBLOCK : 0);
	if (!strcmp(cmd, "big")) {
		big(fd);
	} else if (!strcmp(cmd, "roundtrip")) {	/* n messages, 20 at a time */
		for (i = 0; i < n; i++) {
			put(fd, i);
			if (i % 20 == 19)
				for (int j = i - 19; j <= i; j++)
					get(fd, j);
		}
	} else if (!strcmp(cmd, "put")) {	/* leave n messages queued */
		for (i = 0; i < n; i++)
			put(fd, i);
	} else if (!strcmp(cmd, "get")) {	/* messages first..first+n-1 */
		for (i = 0; i < n; i++)
			get(fd, atoi(argv[3]) + i);
	} else if (!strcmp(cmd, "fill")) {	/* write until it fails */
		for (i = 0; i < 100; i++) {
			char msg[32];
			int len = snprintf(msg, sizeof(msg), "message %d", i);

			if (write(fd, msg, len) != len)
				break;
		}
		printf("%d %s\n", i, i < 100 ? strerror(errno) : "none");
	} else {
		fprintf(stderr, "usage: reqtest big|roundtrip|put|get|fill|block [n]\n");
		return 2;
	}
	return 0;
}
