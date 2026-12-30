// SPDX-License-Identifier: GPL-2.0
/*
 * wakelat <other|fifo> <hogs>
 *
 * A thread that sleeps until a fixed time, again and again, and looks at how
 * late it starts running. "hogs" busy processes share its CPU.
 */
#define _GNU_SOURCE
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define TARGET_CPU	1
#define SAMPLES		300
#define PERIOD_NS	7000000L	/* 7 ms */
#define MAX_HOGS	8

static long late[SAMPLES];

static int cmp(const void *a, const void *b)
{
	long x = *(const long *)a, y = *(const long *)b;

	return x < y ? -1 : x > y;
}

static void measure(void)
{
	struct timespec next, now;
	int i;

	clock_gettime(CLOCK_MONOTONIC, &next);
	for (i = 0; i < SAMPLES; i++) {
		next.tv_nsec += PERIOD_NS;
		if (next.tv_nsec >= 1000000000L) {
			next.tv_nsec -= 1000000000L;
			next.tv_sec++;
		}
		/* an absolute time: lateness does not add up */
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
		clock_gettime(CLOCK_MONOTONIC, &now);
		late[i] = (now.tv_sec - next.tv_sec) * 1000000000L +
			  now.tv_nsec - next.tv_nsec;
	}
}

static void use_fifo(int priority)
{
	struct sched_param sp = { .sched_priority = priority };

	if (sched_setscheduler(0, SCHED_FIFO, &sp)) {
		perror("sched_setscheduler");
		exit(1);
	}
}

/* Time on the run queue and number of times this thread got the CPU. */
static void schedstat(unsigned long long *wait, unsigned long long *slices)
{
	unsigned long long run;
	FILE *f = fopen("/proc/thread-self/schedstat", "r");

	if (!f || fscanf(f, "%llu %llu %llu", &run, wait, slices) != 3) {
		perror("schedstat");
		exit(1);
	}
	fclose(f);
}

int main(int argc, char **argv)
{
	unsigned long long wait0, wait1, n0, n1;
	int hogs, fifo, i;
	pid_t pid[MAX_HOGS];
	cpu_set_t set;

	if (argc != 3) {
		fprintf(stderr, "usage: wakelat <other|fifo> <hogs>\n");
		return 2;
	}
	fifo = !strcmp(argv[1], "fifo");
	hogs = atoi(argv[2]);
	if (hogs < 0 || hogs > MAX_HOGS)
		return 2;

	CPU_ZERO(&set);
	CPU_SET(TARGET_CPU, &set);
	sched_setaffinity(0, sizeof(set), &set);

	for (i = 0; i < hogs; i++) {
		pid[i] = fork();
		if (pid[i] < 0) {
			/* kill(-1, ...) below would mean "everybody" */
			perror("fork");
			return 1;
		}
		if (!pid[i]) {
			prctl(PR_SET_PDEATHSIG, SIGKILL);
			for (;;)
				;
		}
	}
	/* after fork(): the hogs stay SCHED_OTHER */
	if (fifo)
		use_fifo(50);
	usleep(100000);

	schedstat(&wait0, &n0);
	measure();
	schedstat(&wait1, &n1);
	qsort(late, SAMPLES, sizeof(late[0]), cmp);
	printf("mode=%s policy=%d hogs=%d p50_us=%ld p90_us=%ld max_us=%ld avg_wait_us=%llu\n",
	       argv[1], sched_getscheduler(0), hogs, late[SAMPLES / 2] / 1000,
	       late[SAMPLES * 9 / 10] / 1000, late[SAMPLES - 1] / 1000,
	       n1 > n0 ? (wait1 - wait0) / (n1 - n0) / 1000 : 0);

	for (i = 0; i < hogs; i++) {
		kill(pid[i], SIGKILL);
		waitpid(pid[i], NULL, 0);
	}
	return 0;
}
