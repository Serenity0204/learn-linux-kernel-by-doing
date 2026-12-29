// SPDX-License-Identifier: GPL-2.0
/* Processes with a known shape, for test.sh. */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define MEM (8 * 1024 * 1024)

static void *nap(void *unused)
{
	for (;;)
		pause();
	return NULL;
}

static void *nothing(void *arg)
{
	return arg;
}

static void announce(const char *path, int pid)
{
	FILE *f = fopen(path, "w");

	if (!f)
		exit(1);
	fprintf(f, "%d\n", pid);
	fclose(f);
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";
	const char *file = argc > 2 ? argv[2] : "/dev/null";
	pthread_t t[2];
	int i, j;

	if (!strcmp(cmd, "zombie")) {
		/* A child that is dead and that nobody reaps. */
		pid_t pid = fork();

		if (pid == 0)
			_exit(0);
		announce(file, pid);
		for (;;)
			pause();
	}
	if (!strcmp(cmd, "leader")) {
		/* 8 MiB, three threads, and then the main thread leaves. */
		char *mem = malloc(MEM);

		if (!mem)
			return 1;
		memset(mem, 1, MEM);
		for (i = 0; i < 2; i++)
			if (pthread_create(&t[i], NULL, nap, mem))
				return 1;
		announce(file, getpid());
		syscall(SYS_exit, 0);
	}
	if (!strcmp(cmd, "churn")) {
		/* Processes and threads that come and go. */
		for (i = 0; i < 100; i++) {
			for (j = 0; j < 4; j++) {
				if (fork() == 0) {
					pthread_create(&t[0], NULL, nothing, NULL);
					_exit(0);
				}
			}
			while (wait(NULL) > 0)
				;
		}
		return 0;
	}
	fprintf(stderr, "usage: %s zombie|leader <pidfile> | churn\n", argv[0]);
	return 1;
}
