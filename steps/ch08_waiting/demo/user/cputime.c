// SPDX-License-Identifier: GPL-2.0
/* How much CPU does it take to wait 2 seconds for a message? */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

static void measure(const char *name, int flags)
{
	struct rusage ru;
	char path[64], line[256];
	long calls = 0;
	pid_t pid = fork();
	FILE *f;

	if (pid == 0) {
		int fd = open("/dev/waitdemo", O_RDONLY | flags);
		char buf[64];

		/* with O_NONBLOCK this spins: ask, EAGAIN, ask again */
		do
			calls++;
		while (read(fd, buf, sizeof(buf)) < 0 && errno == EAGAIN);
		printf("%-9s read() calls: %ld\n", name, calls);
		fflush(stdout);
		_exit(0);
	}
	sleep(2);
	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (f && fgets(line, sizeof(line), f))
		printf("%-9s state while waiting: %c\n", name, strrchr(line, ')')[2]);
	if (f)
		fclose(f);
	fflush(stdout);
	f = fopen("/dev/waitdemo", "w");
	fputs("go\n", f);
	fclose(f);
	wait4(pid, NULL, 0, &ru);
	printf("%-9s CPU time: %.2f s\n", name,
	       ru.ru_utime.tv_sec + ru.ru_stime.tv_sec +
	       (ru.ru_utime.tv_usec + ru.ru_stime.tv_usec) / 1e6);
	fflush(stdout);
}

int main(void)
{
	measure("busy", O_NONBLOCK);
	measure("blocking", 0);
	return 0;
}
