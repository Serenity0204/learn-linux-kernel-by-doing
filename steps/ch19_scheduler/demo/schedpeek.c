// SPDX-License-Identifier: GPL-2.0
/*
 * schedpeek <share|rt>: two busy processes on CPU 1, and what the scheduler
 * wrote down about them.
 *
 *   share: SCHED_OTHER with nice 0 and nice 5
 *   rt:    a SCHED_FIFO process against a SCHED_OTHER one
 */
#define _GNU_SOURCE
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define SECONDS 4

struct info {
	double runtime_ms, vruntime_ms, slice_ms;
	long weight, switches;
};

/* One line of /proc/<pid>/sched: "name : value" */
static void read_info(pid_t pid, struct info *info)
{
	char path[64], line[256], key[64];
	double value;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/sched", pid);
	f = fopen(path, "r");
	if (!f) {
		perror(path);
		exit(1);
	}
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%63s : %lf", key, &value) != 2)
			continue;
		if (!strcmp(key, "se.sum_exec_runtime"))
			info->runtime_ms = value;
		else if (!strcmp(key, "se.vruntime"))
			info->vruntime_ms = value;
		else if (!strcmp(key, "se.slice"))
			info->slice_ms = value / 1e6;
		else if (!strcmp(key, "se.load.weight"))
			info->weight = value / 1024;
		else if (!strcmp(key, "nr_involuntary_switches"))
			info->switches = value;
	}
	fclose(f);
}

static pid_t hog(int nice_value, int fifo_priority)
{
	struct sched_param sp = { .sched_priority = fifo_priority };
	cpu_set_t set;
	pid_t pid = fork();

	if (pid)
		return pid;
	prctl(PR_SET_PDEATHSIG, SIGKILL);
	CPU_ZERO(&set);
	CPU_SET(1, &set);
	sched_setaffinity(0, sizeof(set), &set);
	setpriority(PRIO_PROCESS, 0, nice_value);
	if (fifo_priority && sched_setscheduler(0, SCHED_FIFO, &sp))
		perror("sched_setscheduler");
	for (;;)
		;
}

/* weight and slice as they are now, the rest as the difference */
static void print_row(const char *name, const struct info *before,
		      const struct info *after)
{
	printf("%-8s %7ld %9.2f %11.0f %9.0f %11ld\n", name, after->weight,
	       after->slice_ms, after->runtime_ms - before->runtime_ms,
	       after->vruntime_ms - before->vruntime_ms,
	       after->switches - before->switches);
}

int main(int argc, char **argv)
{
	struct info a0 = {0}, b0 = {0}, a1 = {0}, b1 = {0};
	const char *name[2] = { "nice 0", "nice 5" };
	int rt = argc == 2 && !strcmp(argv[1], "rt");
	pid_t a, b;

	if (argc != 2 || (!rt && strcmp(argv[1], "share"))) {
		fprintf(stderr, "usage: schedpeek <share|rt>\n");
		return 2;
	}
	if (rt) {
		name[0] = "FIFO 10";
		name[1] = "nice 0";
	}
	a = hog(0, rt ? 10 : 0);
	b = hog(rt ? 0 : 5, 0);
	sleep(1);
	read_info(a, &a0);
	read_info(b, &b0);
	sleep(SECONDS);
	read_info(a, &a1);
	read_info(b, &b1);

	printf("%-8s %7s %9s %11s %9s %11s\n", "", "weight", "slice_ms",
	       "runtime_ms", "vrun_ms", "preempted");
	print_row(name[0], &a0, &a1);
	print_row(name[1], &b0, &b1);
	kill(a, SIGKILL);
	kill(b, SIGKILL);
	while (wait(NULL) > 0)
		;
	return 0;
}
