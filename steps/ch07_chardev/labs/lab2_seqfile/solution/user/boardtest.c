// SPDX-License-Identifier: GPL-2.0
/* Tests for the message board: boardtest open <file> | long | proc | debugfs | stress */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(cond, ...) do {						\
	if (!(cond)) {							\
		printf("    " __VA_ARGS__);				\
		printf("\n");						\
		exit(1);						\
	}								\
} while (0)

static void post(const char *dev, const char *text)
{
	int fd = open(dev, O_WRONLY);

	CHECK(fd >= 0, "cannot open %s: %s", dev, strerror(errno));
	CHECK(write(fd, text, strlen(text)) == (long)strlen(text),
	      "write to %s: %s", dev, strerror(errno));
	close(fd);
}

static void clear_board(void)
{
	post("/dev/boardctl", "clear");
}

/* Appends everything that is left in @fd to @buf, 8 bytes per read(). */
static void slurp(int fd, char *buf, size_t size)
{
	size_t len = strlen(buf);
	long n;

	while (len + 9 < size && (n = read(fd, buf + len, 8)) > 0) {
		len += n;
		buf[len] = '\0';
	}
	CHECK(len + 9 < size, "the file does not end: ->next() must move *pos");
}

/* Reads a little, changes the list, reads the rest: only an iterator sees it. */
static void iterate(const char *file, const char *first)
{
	char buf[8192] = "";
	long n;
	int fd;

	clear_board();
	post("/dev/board0", "first");
	post("/dev/board1", "second");

	fd = open(file, O_RDONLY);
	CHECK(fd >= 0, "cannot open %s: %s", file, strerror(errno));
	n = read(fd, buf, 8);
	CHECK(n == 8, "first read of %s returned %ld, expected 8", file, n);
	post("/dev/board2", "late");	/* hangs if ->stop() did not unlock */
	slurp(fd, buf, sizeof(buf));
	close(fd);
	CHECK(!strncmp(buf + strspn(buf, "0123456789 "), first, strlen(first)),
	      "%s does not start with \"%s\"", file, first);
	CHECK(strstr(buf, "second"), "%s lost a message after a short read", file);
	CHECK(strstr(buf, "late"),
	      "%s: a message posted during the read is missing (not an iterator?)",
	      file);

	/* the list shrinks under the reader: it must simply end */
	fd = open(file, O_RDONLY);
	buf[0] = '\0';
	n = read(fd, buf, 8);
	CHECK(n == 8, "first read of %s returned %ld, expected 8", file, n);
	buf[n] = '\0';
	clear_board();
	slurp(fd, buf, sizeof(buf));
	CHECK(!strstr(buf, "late"), "%s still shows messages that were cleared", file);
	close(fd);
}

/* Four writers, two readers and somebody who clears, all at once. */
static void stress(void)
{
	int i, j, st;

	for (i = 0; i < 7; i++) {
		if (fork())
			continue;
		for (j = 0; j < 200; j++) {
			if (i < 4) {
				char dev[] = "/dev/board0";

				dev[10] += i;
				post(dev, "stress");
			} else if (i < 6) {
				char buf[4096];
				int fd = open(i == 4 ? "/proc/board" :
					      "/sys/kernel/debug/board/records",
					      O_RDONLY);

				CHECK(fd >= 0, "open: %s", strerror(errno));
				while (read(fd, buf, sizeof(buf)) > 0)
					;
				close(fd);
			} else if (j % 20 == 0) {
				clear_board();
			}
		}
		exit(0);
	}
	while (wait(&st) > 0)
		CHECK(WIFEXITED(st) && !WEXITSTATUS(st), "a stress process failed");
	clear_board();
}

static void longline(void)
{
	char big[100];
	int fd = open("/dev/board0", O_WRONLY);

	CHECK(fd >= 0, "cannot open /dev/board0: %s", strerror(errno));
	memset(big, 'x', sizeof(big));
	CHECK(write(fd, big, sizeof(big)) == -1 && errno == EINVAL,
	      "a 100 byte message must fail with EINVAL");
	CHECK(write(fd, big, 63) == 63, "a 63 byte message must be accepted");
	CHECK(write(fd, "a\nb", 3) == -1 && errno == EINVAL,
	      "a message with two lines must fail with EINVAL");
}

static void run(int argc, char **argv)
{
	if (argc > 2 && !strcmp(argv[1], "open")) {
		CHECK(open(argv[2], O_RDONLY) >= 0, "open %s: %s", argv[2],
		      strerror(errno));
	} else if (argc > 1 && !strcmp(argv[1], "long")) {
		longline();
	} else if (argc > 1 && !strcmp(argv[1], "proc")) {
		iterate("/proc/board", "board0 first\n");
	} else if (argc > 1 && !strcmp(argv[1], "debugfs")) {
		iterate("/sys/kernel/debug/board/records", "id minor len text\n");
	} else if (argc > 1 && !strcmp(argv[1], "stress")) {
		stress();
	} else {
		CHECK(0, "usage: boardtest open <file> | long | proc | debugfs | stress");
	}
}

/* The test runs in a child: a lock that is never released must not hang us. */
int main(int argc, char **argv)
{
	pid_t pid;
	int i, st;

	setvbuf(stdout, NULL, _IONBF, 0);
	pid = fork();
	if (pid == 0) {
		setpgid(0, 0);
		run(argc, argv);
		exit(0);
	}
	setpgid(pid, pid);
	for (i = 0; i < 3000; i++) {
		if (waitpid(pid, &st, WNOHANG) == pid)
			return !(WIFEXITED(st) && !WEXITSTATUS(st));
		usleep(10000);
	}
	printf("    超过 30 秒没结束：锁没放？（->stop() 和 ->start() 要配对）\n");
	kill(-pid, SIGKILL);
	return 1;
}
