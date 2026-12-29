// SPDX-License-Identifier: GPL-2.0
/* Tests for /dev/worker: worktest submit | timeout | stop | abandon | stress */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "worker.h"

#define CHECK(cond, ...) do {						\
	if (!(cond)) {							\
		printf("    " __VA_ARGS__);				\
		printf("\n");						\
		exit(1);						\
	}								\
} while (0)

static int fd;

static long now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Returns 0 or the errno of WORK_SUBMIT; checks the result of a success. */
static int submit(unsigned int input, unsigned int work_ms,
		  unsigned int timeout_ms)
{
	struct work_args a = { .input = input, .work_ms = work_ms,
			       .timeout_ms = timeout_ms };

	if (ioctl(fd, WORK_SUBMIT, &a))
		return errno;
	CHECK(a.result == input * input, "submit(%u): result %u, expected %u",
	      input, a.result, input * input);
	return 0;
}

static struct work_stat stats(void)
{
	struct work_stat s;

	CHECK(!ioctl(fd, WORK_STAT, &s), "WORK_STAT: %s", strerror(errno));
	return s;
}

static void wait_for(unsigned int queued, unsigned int busy)
{
	struct work_stat s;
	int i;

	for (i = 0; i < 1000; i++) {
		s = stats();
		if (s.queued == queued && s.busy == busy)
			return;
		usleep(10000);
	}
	CHECK(0, "expected queued=%u busy=%u, stays at queued=%u busy=%u",
	      queued, busy, s.queued, s.busy);
}

static void all_freed(void)
{
	int i;

	for (i = 0; i < 1000 && stats().live; i++)
		usleep(10000);
	CHECK(!stats().live, "%u requests were never freed (live in WORK_STAT)",
	      stats().live);
}

/* A submitter in its own thread. */
struct job {
	pthread_t thread;
	unsigned int input, work_ms, timeout_ms;
	int err;
};

static void *job_fn(void *p)
{
	struct job *j = p;

	j->err = submit(j->input, j->work_ms, j->timeout_ms);
	return NULL;
}

static void start(struct job *j, unsigned int input, unsigned int work_ms)
{
	*j = (struct job){ .input = input, .work_ms = work_ms };
	CHECK(!pthread_create(&j->thread, NULL, job_fn, j), "pthread_create");
}

static int join(struct job *j)
{
	pthread_join(j->thread, NULL);
	return j->err;
}

static void t_submit(void)
{
	struct job jobs[8];
	long t;
	int i, err;

	err = submit(7, 10, 0);
	CHECK(!err, "submit: %s", strerror(err));
	for (i = 0; i < 8; i++)
		start(&jobs[i], i + 2, 20);
	for (i = 0; i < 8; i++) {
		err = join(&jobs[i]);
		CHECK(!err, "one of 8 submitters: %s", strerror(err));
	}
	/* one thread does one job at a time */
	t = now_ms();
	start(&jobs[0], 3, 300);
	start(&jobs[1], 4, 300);
	CHECK(!join(&jobs[0]) && !join(&jobs[1]), "two jobs failed");
	t = now_ms() - t;
	CHECK(t >= 600, "two 300 ms jobs took %ld ms: not done one by one in the worker", t);
	all_freed();
}

static void on_usr1(int sig)
{
}

static void t_timeout(void)
{
	struct job long_job;
	long t;
	pid_t pid;
	int err, st;

	/* given up while the worker has it */
	t = now_ms();
	err = submit(2, 4000, 50);
	t = now_ms() - t;
	CHECK(err == ETIMEDOUT, "4000 ms job, 50 ms limit: got \"%s\", expected ETIMEDOUT",
	      strerror(err));
	CHECK(t < 2000, "a 50 ms limit took %ld ms: do not wait for the worker after it", t);
	all_freed();	/* the worker finishes it later, then frees it */

	/* given up while it is still queued */
	start(&long_job, 3, 8000);
	wait_for(0, 1);
	t = now_ms();
	err = submit(4, 0, 100);
	t = now_ms() - t;
	CHECK(err == ETIMEDOUT, "queued behind a long job: got \"%s\", expected ETIMEDOUT",
	      strerror(err));
	CHECK(t < 2000, "a 100 ms limit took %ld ms: do not wait for the worker after it", t);

	/* a signal */
	pid = fork();
	if (pid == 0) {
		struct sigaction sa = { .sa_handler = on_usr1 };	/* no SA_RESTART */

		sigaction(SIGUSR1, &sa, NULL);
		exit(submit(5, 0, 0));
	}
	wait_for(2, 1);	/* the abandoned one and the child's */
	kill(pid, SIGUSR1);
	t = now_ms();
	CHECK(waitpid(pid, &st, 0) == pid, "waitpid");
	CHECK(WIFEXITED(st) && WEXITSTATUS(st) == EINTR,
	      "a signal while waiting: expected EINTR, got status %d", WEXITSTATUS(st));
	CHECK(now_ms() - t < 2000, "the signal did not end the wait at once");

	/* SIGKILL must work too */
	pid = fork();
	if (pid == 0)
		exit(submit(6, 0, 10000));
	wait_for(3, 1);
	kill(pid, SIGKILL);
	CHECK(waitpid(pid, &st, 0) == pid && WIFSIGNALED(st), "SIGKILL did not end the submitter");

	CHECK(!join(&long_job), "the long job failed");
	wait_for(0, 0);
	all_freed();
}

static void stop(void)
{
	long t = now_ms();

	CHECK(!ioctl(fd, WORK_STOP), "WORK_STOP: %s", strerror(errno));
	t = now_ms() - t;
	CHECK(t < 10000, "WORK_STOP took %ld ms: the thread sleeps through kthread_stop()", t);
}

static void start_worker(void)
{
	CHECK(!ioctl(fd, WORK_START), "WORK_START: %s", strerror(errno));
}

static void t_stop(void)
{
	struct job jobs[3];
	int i, err;

	start(&jobs[0], 2, 30000);	/* below the harness limit */
	wait_for(0, 1);
	start(&jobs[1], 3, 0);
	start(&jobs[2], 4, 0);
	wait_for(2, 1);
	stop();
	for (i = 0; i < 3; i++) {
		err = join(&jobs[i]);
		CHECK(err == ESHUTDOWN, "waiter %d after WORK_STOP: got \"%s\", expected ESHUTDOWN",
		      i, err ? strerror(err) : "success");
	}
	all_freed();
	err = submit(5, 0, 0);
	CHECK(err == ESHUTDOWN, "submit while stopped: got \"%s\", expected ESHUTDOWN",
	      err ? strerror(err) : "success");
	stop();		/* twice is fine */
	start_worker();
	start_worker();
	err = submit(6, 0, 0);
	CHECK(!err, "submit after WORK_START: %s", strerror(err));
	all_freed();
}

/* Leaves requests behind that nobody waits for; rmmod has to clean them up. */
static void t_abandon(void)
{
	CHECK(submit(2, WORK_MS_MAX, 10) == ETIMEDOUT, "expected ETIMEDOUT");
	CHECK(submit(3, WORK_MS_MAX, 10) == ETIMEDOUT, "expected ETIMEDOUT");
}

static void *stress_fn(void *p)
{
	unsigned int i, seed = (unsigned long)p;
	int err;

	for (i = 0; i < 100; i++) {
		unsigned int work = rand_r(&seed) % 3;

		err = submit(i, work, rand_r(&seed) % 2 ? 0 : 1 + rand_r(&seed) % 3);
		CHECK(!err || err == ETIMEDOUT || err == ESHUTDOWN,
		      "submit under load: %s", strerror(err));
	}
	return NULL;
}

static void t_stress(void)
{
	pthread_t t[6];
	int i;

	for (i = 0; i < 6; i++)
		pthread_create(&t[i], NULL, stress_fn, (void *)(long)(i + 1));
	for (i = 0; i < 40; i++) {
		usleep(5000);
		stop();
		start_worker();
	}
	for (i = 0; i < 6; i++)
		pthread_join(t[i], NULL);
	all_freed();
}

/* The test runs in a child: a waiter that is never woken must not hang us. */
int main(int argc, char **argv)
{
	static const struct { const char *name; void (*fn)(void); } tests[] = {
		{ "submit", t_submit }, { "timeout", t_timeout },
		{ "stop", t_stop }, { "abandon", t_abandon },
		{ "stress", t_stress },
	};
	unsigned int i;
	pid_t pid;
	int n, st;

	setvbuf(stdout, NULL, _IONBF, 0);
	for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
		if (argc < 2 || strcmp(argv[1], tests[i].name))
			continue;
		pid = fork();
		if (pid == 0) {
			setpgid(0, 0);
			fd = open("/dev/worker", O_RDWR);
			CHECK(fd >= 0, "cannot open /dev/worker: %s", strerror(errno));
			tests[i].fn();
			exit(0);
		}
		setpgid(pid, pid);
		for (n = 0; n < 6000; n++) {
			if (waitpid(pid, &st, WNOHANG) == pid) {
				kill(-pid, SIGKILL);
				return !(WIFEXITED(st) && !WEXITSTATUS(st));
			}
			usleep(10000);
		}
		printf("    超过 60 秒没结束：有进程睡下后没人叫醒\n");
		kill(-pid, SIGKILL);
		return 1;
	}
	printf("usage: worktest submit|timeout|stop|abandon|stress\n");
	return 1;
}
