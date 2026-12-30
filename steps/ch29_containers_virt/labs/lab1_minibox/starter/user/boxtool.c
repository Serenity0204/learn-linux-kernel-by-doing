// SPDX-License-Identifier: GPL-2.0
/*
 * The things test.sh runs inside your container. Nothing to do here.
 *
 * boxtool escape FILE  try the classic way out of a chroot, then look for FILE
 * boxtool spawn N      start N children that only sleep, say how many started
 * boxtool eat MIB      allocate and touch MIB megabytes
 * boxtool burn MS      keep one CPU busy for MS milliseconds
 */
#define _GNU_SOURCE
#include <err.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int escape(const char *file)
{
	int i;

	/*
	 * A process whose working directory is outside its root can walk up
	 * freely: make a new root below us and stay where we are.
	 */
	mkdir("/.escape", 0755);
	if (chroot("/.escape"))
		err(1, "chroot");
	for (i = 0; i < 64; i++)
		if (chdir(".."))
			break;
	if (chroot("."))
		err(1, "chroot");
	if (!access(file, F_OK)) {
		printf("ESCAPED: %s is visible\n", file);
		return 1;
	}
	printf("stayed inside\n");
	return 0;
}

static int spawn(int n)
{
	pid_t pid[256];
	int i;

	if (n > 256)
		n = 256;
	for (i = 0; i < n; i++) {
		pid[i] = fork();
		if (pid[i] < 0)
			break;
		if (!pid[i]) {
			pause();
			_exit(0);
		}
	}
	printf("spawned %d\n", i);
	n = i;
	for (i = 0; i < n; i++) {
		kill(pid[i], SIGKILL);
		waitpid(pid[i], NULL, 0);
	}
	return 0;
}

static int eat(long mib)
{
	size_t len = (size_t)mib << 20;
	char *p;

	p = mmap(NULL, len, PROT_READ | PROT_WRITE,
		 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
		err(1, "mmap");
	/* memory is charged when a page is first written, not at mmap() */
	memset(p, 1, len);
	printf("ate %ld MiB\n", mib);
	return 0;
}

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}

static int burn(long ms)
{
	long long end = now_ms() + ms;

	while (now_ms() < end)
		;
	printf("burned %ld ms\n", ms);
	return 0;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc == 3 && !strcmp(argv[1], "escape"))
		return escape(argv[2]);
	if (argc == 3 && !strcmp(argv[1], "spawn"))
		return spawn(atoi(argv[2]));
	if (argc == 3 && !strcmp(argv[1], "eat"))
		return eat(atol(argv[2]));
	if (argc == 3 && !strcmp(argv[1], "burn"))
		return burn(atol(argv[2]));
	errx(2, "usage: boxtool escape|spawn|eat|burn ARG");
}
