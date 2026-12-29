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

static __attribute__((unused)) void *low(void *arg)
{
	pthread_mutex_lock(&lock);
	note("L_lock");
	sem_post(&l_has_lock);
	burn(50);
	note("L_unlock");
	pthread_mutex_unlock(&lock);
	return NULL;
}

static __attribute__((unused)) void *high(void *arg)
{
	double start = now_ms(CLOCK_MONOTONIC);

	note("H_wants");
	pthread_mutex_lock(&lock);
	note("H_lock");
	h_waited_ms = now_ms(CLOCK_MONOTONIC) - start;
	pthread_mutex_unlock(&lock);
	return NULL;
}

static __attribute__((unused)) void *medium(void *arg)
{
	burn(300);
	note("M_done");
	return NULL;
}

/* A SCHED_FIFO thread on TARGET_CPU. */
static __attribute__((unused)) pthread_t start_rt(void *(*fn)(void *),
						  int priority)
{
	/* TODO(3): create it with these attributes and return it */
	return 0;
}

static void init_lock(int pi)
{
	/* TODO(4): with "pi", the mutex has to lend priority to its owner */
	pthread_mutex_init(&lock, NULL);
}

static void run_threads(void)
{
	/*
	 * TODO(3): pin yourself to TARGET_CPU and become SCHED_FIFO PRIO_MAIN.
	 * Start L and wait until it holds the lock. Start H and M, then wait
	 * for all three.
	 */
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
