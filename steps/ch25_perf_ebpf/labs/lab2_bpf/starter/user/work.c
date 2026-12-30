// SPDX-License-Identifier: GPL-2.0
/*
 * The programs you watch. Their numbers are fixed, so that a test can check them.
 *   work io      300 writes of 10 bytes and 200 writes of 100 bytes to /dev/null
 *   work spawn   starts /bin/true 5 times
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	char buf[100] = { 0 };
	int i, fd;

	if (argc > 1 && !strcmp(argv[1], "io")) {
		fd = open("/dev/null", O_WRONLY);
		if (fd < 0)
			return 1;
		for (i = 0; i < 500; i++)
			if (write(fd, buf, i < 300 ? 10 : 100) < 0)
				return 1;
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "spawn")) {
		printf("parent pid=%d\n", getpid());
		fflush(stdout);
		for (i = 0; i < 5; i++) {
			if (fork() == 0) {
				execl("/bin/true", "true", (char *)NULL);
				_exit(127);
			}
			wait(NULL);
		}
		return 0;
	}
	fprintf(stderr, "usage: work io|spawn\n");
	return 2;
}
