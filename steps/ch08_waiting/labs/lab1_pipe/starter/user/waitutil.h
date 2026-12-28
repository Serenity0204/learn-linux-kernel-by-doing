/* SPDX-License-Identifier: GPL-2.0 */
/* Helpers for tests that must notice "it is asleep" and "it never woke up". */
#ifndef WAITUTIL_H
#define WAITUTIL_H

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define LIMIT_MS	3000	/* generous: a correct driver needs microseconds */

#define CHECK(cond, ...) do {						\
	if (!(cond)) {							\
		int e_ = errno;						\
		printf("    " __VA_ARGS__);				\
		printf(e_ ? "  (errno: %s)\n" : "\n", strerror(e_));	\
		exit(1);						\
	}								\
} while (0)

static inline int xopen(const char *dev, int flags)
{
	int fd = open(dev, O_RDWR | flags);

	CHECK(fd >= 0, "cannot open %s", dev);
	return fd;
}

/* The state letter of a task, as ps shows it. */
static inline char task_state(pid_t pid)
{
	char path[64], line[256], *p;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f)
		return '?';
	p = fgets(line, sizeof(line), f) ? strrchr(line, ')') : NULL;
	fclose(f);
	return p ? p[2] : '?';
}

/*
 * Waits until the task stays in one of the @want states for 20 samples in a
 * row, or has exited ('Z'). Returns the last state seen, 0 after the limit.
 */
static inline char wait_state(pid_t pid, const char *want)
{
	int i, same = 0;

	for (i = 0; i < LIMIT_MS; i++) {
		char s = task_state(pid);

		if (s == 'Z')
			return s;
		same = strchr(want, s) ? same + 1 : 0;
		if (same == 20)
			return s;
		usleep(1000);
	}
	return 0;
}

/* Returns the exit status, or -1 if the child is still running at the limit. */
static inline int wait_exit(pid_t pid)
{
	int i, st;

	for (i = 0; i < LIMIT_MS; i++) {
		if (waitpid(pid, &st, WNOHANG) == pid)
			return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
		usleep(1000);
	}
	return -1;
}

/* Runs one test in its own process group, so that nothing can hang for ever. */
static inline int run_test(void (*test)(void))
{
	pid_t pid;
	int i, st;

	setvbuf(stdout, NULL, _IONBF, 0);
	pid = fork();
	if (pid == 0) {
		setpgid(0, 0);
		test();
		exit(0);
	}
	setpgid(pid, pid);
	for (i = 0; i < 1500; i++) {
		if (waitpid(pid, &st, WNOHANG) == pid) {
			kill(-pid, SIGKILL);	/* children left behind */
			return !(WIFEXITED(st) && !WEXITSTATUS(st));
		}
		usleep(10000);
	}
	printf("    timed out after 15 s: something sleeps and nobody wakes it\n");
	kill(-pid, SIGKILL);
	return 1;
}

#endif
