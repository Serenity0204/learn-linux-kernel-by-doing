// SPDX-License-Identifier: GPL-2.0
/*
 * inversion <plain|pi>
 *
 * Three SCHED_FIFO threads on one CPU. L takes a mutex, H wants it, M only
 * uses the CPU. The program prints the order in which things happened.
 */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TARGET_CPU	1
#define PRIO_L		10
#define PRIO_M		20
#define PRIO_H		30
#define PRIO_MAIN	40

static pthread_mutex_t lock;
static sem_t l_has_lock;
static char order[128];
static pthread_mutex_t order_lock = PTHREAD_MUTEX_INITIALIZER;
static double h_waited_ms;

static void note(const char *what)
{
	pthread_mutex_lock(&order_lock);
	strcat(order, " ");
	strcat(order, what);
	pthread_mutex_unlock(&order_lock);
}

static double now_ms(clockid_t clock)
{
	struct timespec ts;

	clock_gettime(clock, &ts);
	return ts.tv_sec * 1e3 + ts.tv_nsec / 1e6;
}

/* Use "ms" milliseconds of CPU time. Time spent waiting does not count. */
static void burn(int ms)
{
	double end = now_ms(CLOCK_THREAD_CPUTIME_ID) + ms;

	while (now_ms(CLOCK_THREAD_CPUTIME_ID) < end)
		;
}

static void *low(void *arg)
{
	pthread_mutex_lock(&lock);
	note("L_lock");
	sem_post(&l_has_lock);
	burn(50);
	note("L_unlock");
	pthread_mutex_unlock(&lock);
	return NULL;
}

static void *high(void *arg)
{
	double start = now_ms(CLOCK_MONOTONIC);

	note("H_wants");
	pthread_mutex_lock(&lock);
	note("H_lock");
	h_waited_ms = now_ms(CLOCK_MONOTONIC) - start;
	pthread_mutex_unlock(&lock);
	return NULL;
}

static void *medium(void *arg)
{
	burn(300);
	note("M_done");
	return NULL;
}

/* A SCHED_FIFO thread on TARGET_CPU. */
static pthread_t start_rt(void *(*fn)(void *), int priority)
{
	struct sched_param sp = { .sched_priority = priority };
	pthread_attr_t attr;
	cpu_set_t set;
	pthread_t t;
	int err;

	CPU_ZERO(&set);
	CPU_SET(TARGET_CPU, &set);
	pthread_attr_init(&attr);
	/* without this the thread copies the policy of its creator */
	pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
	pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
	pthread_attr_setschedparam(&attr, &sp);
	pthread_attr_setaffinity_np(&attr, sizeof(set), &set);
	err = pthread_create(&t, &attr, fn, NULL);
	if (err) {
		fprintf(stderr, "pthread_create: %s\n", strerror(err));
		exit(1);
	}
	return t;
}

static void init_lock(int pi)
{
	pthread_mutexattr_t attr;

	pthread_mutexattr_init(&attr);
	if (pi)
		pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT);
	pthread_mutex_init(&lock, &attr);
}

static void run_threads(void)
{
	struct sched_param sp = { .sched_priority = PRIO_MAIN };
	pthread_t l, m, h;
	cpu_set_t set;

	/* the director: on the same CPU, above all three */
	CPU_ZERO(&set);
	CPU_SET(TARGET_CPU, &set);
	sched_setaffinity(0, sizeof(set), &set);
	if (sched_setscheduler(0, SCHED_FIFO, &sp)) {
		perror("sched_setscheduler");
		exit(1);
	}

	l = start_rt(low, PRIO_L);
	sem_wait(&l_has_lock);		/* L runs only while we sleep */
	h = start_rt(high, PRIO_H);	/* neither runs yet ... */
	m = start_rt(medium, PRIO_M);
	pthread_join(h, NULL);		/* ... now H runs, then M or L */
	pthread_join(m, NULL);
	pthread_join(l, NULL);
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		fprintf(stderr, "usage: inversion <plain|pi>\n");
		return 2;
	}
	sem_init(&l_has_lock, 0, 0);
	init_lock(!strcmp(argv[1], "pi"));
	run_threads();
	printf("mode=%s H waited %.0f ms; order:%s\n", argv[1], h_waited_ms,
	       order);
	return 0;
}
