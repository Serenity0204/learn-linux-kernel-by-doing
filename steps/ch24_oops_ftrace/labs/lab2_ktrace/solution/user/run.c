// SPDX-License-Identifier: GPL-2.0
/*
 * run one N     register itself, one write of N rounds to the victim, stop
 * run stress N  register itself, N writes of one round each (0 = for ever)
 * Prints its PID. Everything is opened before "add", so only the victim's
 * work is counted. No need to edit this file.
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int put(int fd, const char *s)
{
	return write(fd, s, strlen(s)) == (ssize_t)strlen(s) ? 0 : -1;
}

int main(int argc, char **argv)
{
	int kt = open("/proc/ktrace", O_WRONLY);
	int vic = open("/proc/victim", O_WRONLY);
	char cmd[32];
	long n, i;

	if (argc != 3 || kt < 0 || vic < 0) {
		fprintf(stderr, "run: cannot open /proc/ktrace and /proc/victim\n");
		return 1;
	}
	/*
	 * The program lives on a 9p share: a page fault while we are being
	 * watched would read it from there, and 9p allocates memory in our name.
	 */
	if (mlockall(MCL_CURRENT | MCL_FUTURE)) {
		perror("run: mlockall");
		return 1;
	}
	n = atol(argv[2]);
	printf("%d\n", getpid());
	fflush(stdout);
	snprintf(cmd, sizeof(cmd), "add %d", getpid());
	if (put(kt, cmd)) {
		perror("run: add");
		return 1;
	}
	if (!strcmp(argv[1], "one")) {
		put(vic, argv[2]);
	} else {
		for (i = 0; !n || i < n; i++) {
			put(vic, "1");
			if (i % 100 == 99)
				put(vic, "release");
		}
	}
	/* fails harmlessly if ktrace was unloaded meanwhile */
	snprintf(cmd, sizeof(cmd), "stop %d", getpid());
	put(kt, cmd);
	return 0;
}
