// SPDX-License-Identifier: GPL-2.0
/*
 * cpushare <seconds> <nice>...
 *
 * One busy child per nice value, all on the same CPU. Each child reports how
 * much CPU time it got while they competed.
 */
#define _GNU_SOURCE
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TARGET_CPU 1
#define MAX_KIDS 8

static void pin_to(int cpu)
{
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	if (sched_setaffinity(0, sizeof(set), &set)) {
		perror("sched_setaffinity");
		exit(1);
	}
}

static void set_nice(int value)
{
	if (setpriority(PRIO_PROCESS, 0, value)) {
		perror("setpriority");
		exit(1);
	}
}

static double seconds(clockid_t clock)
{
	struct timespec ts;

	clock_gettime(clock, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* A list such as "0,1" of the CPUs this process may run on. */
static void allowed(char *buf, size_t len)
{
	cpu_set_t set;
	size_t used = 0;
	int cpu;

	sched_getaffinity(0, sizeof(set), &set);
	buf[0] = '\0';
	for (cpu = 0; cpu < CPU_SETSIZE && used < len; cpu++)
		if (CPU_ISSET(cpu, &set))
			used += snprintf(buf + used, len - used, "%s%d",
					 used ? "," : "", cpu);
}

static void child(int go, int out, double duration)
{
	char start;
	double end, used;

	if (read(go, &start, 1) != 1)
		exit(1);
	end = seconds(CLOCK_MONOTONIC) + duration;
	used = seconds(CLOCK_PROCESS_CPUTIME_ID);
	while (seconds(CLOCK_MONOTONIC) < end)
		;
	used = seconds(CLOCK_PROCESS_CPUTIME_ID) - used;
	if (write(out, &used, sizeof(used)) != sizeof(used))
		exit(1);
	exit(0);
}

int main(int argc, char **argv)
{
	int go[2], out[MAX_KIDS][2], nice_of[MAX_KIDS], ready[2];
	char cpus[MAX_KIDS][64], c = 'x';
	double used[MAX_KIDS], total = 0;
	int n = argc - 2, i;

	if (n < 1 || n > MAX_KIDS) {
		fprintf(stderr, "usage: cpushare <seconds> <nice>...\n");
		return 2;
	}
	if (pipe(go) || pipe(ready))
		return 1;
	for (i = 0; i < n; i++) {
		nice_of[i] = atoi(argv[i + 2]);
		if (pipe(out[i]))
			return 1;
		pid_t pid = fork();

		if (pid < 0) {
			perror("fork");
			return 1;
		}
		if (!pid) {
			char list[64] = "";

			/* so that "go" reads end of file if the parent dies */
			close(go[1]);

			pin_to(TARGET_CPU);
			set_nice(nice_of[i]);
			allowed(list, sizeof(list));
			if (write(ready[1], list, sizeof(list)) != sizeof(list))
				exit(1);
			child(go[0], out[i][1], atof(argv[1]));
		}
		if (read(ready[0], cpus[i], sizeof(cpus[i])) != sizeof(cpus[i]))
			return 1;
	}
	/* everybody is set up: start them together */
	for (i = 0; i < n; i++)
		if (write(go[1], &c, 1) != 1)
			return 1;
	for (i = 0; i < n; i++) {
		if (read(out[i][0], &used[i], sizeof(used[i])) != sizeof(used[i]))
			return 1;
		total += used[i];
	}
	for (i = 0; i < n; i++)
		printf("child=%d nice=%d allowed=%s cpu_ms=%.0f share=%.1f\n",
		       i, nice_of[i], cpus[i], used[i] * 1000,
		       100 * used[i] / total);
	while (wait(NULL) > 0)
		;
	return 0;
}
