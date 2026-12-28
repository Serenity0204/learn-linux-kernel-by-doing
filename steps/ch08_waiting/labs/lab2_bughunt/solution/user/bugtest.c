// SPDX-License-Identifier: GPL-2.0
/* One test per mailbox: bugtest 1|2|3|4|5 */
#include "waitutil.h"

/* A child that reads one message and expects "hi". */
static pid_t reader(const char *dev)
{
	pid_t pid = fork();

	if (pid == 0) {
		char buf[17] = "";
		long n = read(xopen(dev, 0), buf, 16);

		CHECK(n == 2 && !strcmp(buf, "hi"), "read returned %ld, expected the message", n);
		exit(0);
	}
	return pid;
}

/* A child that leaves a message, so that a stuck write cannot stop the test. */
static void post(const char *dev)
{
	pid_t pid = fork();

	if (pid == 0) {
		long n = write(xopen(dev, 0), "hi", 2);

		CHECK(n == 2, "write returned %ld", n);
		exit(0);
	}
	CHECK(wait_exit(pid) == 0, "write() to %s did not return", dev);
}

static void must_finish(pid_t pid)
{
	int ret = wait_exit(pid);

	CHECK(ret >= 0, "the message is there, but the reader sleeps on");
	if (ret)
		exit(1);
}

static void t1(void)
{
	pid_t pid = reader("/dev/bug1");
	int i;

	/* slow_work() sleeps uninterruptibly: write while the reader is in it */
	for (i = 0; i < LIMIT_MS && task_state(pid) != 'D'; i++)
		usleep(1000);
	CHECK(i < LIMIT_MS, "the reader never showed up in slow_work(): keep that call");
	post("/dev/bug1");
	must_finish(pid);
}

static void t2(void)
{
	pid_t pid = reader("/dev/bug2");

	CHECK(wait_state(pid, "S") == 'S', "the reader did not go to sleep");
	post("/dev/bug2");
	must_finish(pid);
}

static void t3(void)
{
	pid_t a = reader("/dev/bug3"), b = reader("/dev/bug3"), other;
	int i, st;

	CHECK(wait_state(a, "S") == 'S', "the first reader did not go to sleep");
	CHECK(wait_state(b, "S") == 'S', "the second reader did not go to sleep");
	post("/dev/bug3");
	for (i = 0;; i++) {
		CHECK(i < LIMIT_MS, "neither reader woke up");
		if (waitpid(a, &st, WNOHANG) == a) {
			other = b;
			break;
		}
		if (waitpid(b, &st, WNOHANG) == b) {
			other = a;
			break;
		}
		usleep(1000);
	}
	CHECK(WIFEXITED(st) && !WEXITSTATUS(st),
	      "one message, and the first reader to return did not get it");
	/* the other one has nothing to take: it must go back to sleep */
	CHECK(wait_state(other, "S") == 'S', "one message, but the second reader returned too");
	post("/dev/bug3");
	must_finish(other);
}

static void on_usr1(int sig)
{
}

static void t4(void)
{
	struct sigaction sa = { .sa_handler = on_usr1 };
	pid_t pid;
	int status;

	sigaction(SIGUSR1, &sa, NULL);	/* no SA_RESTART */
	pid = fork();
	if (pid == 0) {
		char c;
		long n = read(xopen("/dev/bug4", 0), &c, 1);

		CHECK(n == -1 && errno == EINTR,
		      "read interrupted by a signal: expected EINTR, got %ld", n);
		exit(0);
	}
	CHECK(wait_state(pid, "S") == 'S', "the reader did not go to sleep");
	kill(pid, SIGUSR1);
	status = wait_exit(pid);
	CHECK(status >= 0, "the signal did not end the read");
	if (status)
		exit(1);
}

static void t5(void)
{
	int fd = xopen("/dev/bug5", 0);
	char buf[16];
	pid_t pid;
	int status;

	post("/dev/bug5");
	pid = fork();
	if (pid == 0) {
		struct pollfd p = { .fd = fd, .events = POLLOUT };
		int n = poll(&p, 1, 10000);

		CHECK(n == 1 && (p.revents & POLLOUT), "poll returned %d", n);
		exit(0);
	}
	CHECK(wait_state(pid, "S") == 'S', "poll() on a full box did not sleep");
	CHECK(read(fd, buf, sizeof(buf)) == 2, "read failed");
	status = wait_exit(pid);
	CHECK(status >= 0, "the box is empty again, but poll(POLLOUT) sleeps on");
	if (status)
		exit(1);
}

int main(int argc, char **argv)
{
	static void (* const tests[])(void) = { t1, t2, t3, t4, t5 };
	int n = argc > 1 ? atoi(argv[1]) : 0;

	if (n < 1 || n > 5) {
		fprintf(stderr, "usage: bugtest 1..5\n");
		return 2;
	}
	return run_test(tests[n - 1]);
}
