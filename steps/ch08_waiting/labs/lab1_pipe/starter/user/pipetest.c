// SPDX-License-Identifier: GPL-2.0
/* Tests for /dev/pipe0 and /dev/pipe1: pipetest nonblock|read|write|signal|poll|async */
#define _GNU_SOURCE
#include <stdatomic.h>
#include <sys/epoll.h>
#include <sys/mman.h>

#include "waitutil.h"

#define P0		"/dev/pipe0"
#define P1		"/dev/pipe1"
#define CAPACITY	64

static void drain(const char *dev)
{
	int fd = xopen(dev, O_NONBLOCK);
	char buf[CAPACITY];

	while (read(fd, buf, sizeof(buf)) > 0)
		;
	close(fd);
}

static void fill(int fd)
{
	char buf[CAPACITY];

	memset(buf, 'f', sizeof(buf));
	CHECK(write(fd, buf, sizeof(buf)) == CAPACITY, "could not fill the pipe");
}

/* A child that reads once and expects exactly @want. */
static pid_t reader(const char *want)
{
	pid_t pid = fork();

	if (pid == 0) {
		char buf[CAPACITY] = "";
		long n = read(xopen(P0, 0), buf, sizeof(buf));

		CHECK(n > 0, "blocking read returned %ld", n);
		CHECK(!want || !strcmp(buf, want), "read got \"%s\"", buf);
		exit(0);
	}
	return pid;
}

static void must_sleep(pid_t pid, const char *who)
{
	char s = wait_state(pid, "S");

	CHECK(s != 'Z', "the %s returned instead of sleeping", who);
	CHECK(s == 'S', "the %s never went to sleep, state is %c", who, task_state(pid));
}

static void must_finish(pid_t pid, const char *who)
{
	int ret = wait_exit(pid);

	CHECK(ret >= 0, "the %s was not woken up", who);
	if (ret)
		exit(1);	/* the child already said why */
}

static void t_nonblock(void)
{
	int fd = xopen(P0, O_NONBLOCK);
	char buf[CAPACITY];
	long n;

	drain(P0);
	n = read(fd, buf, sizeof(buf));
	CHECK(n == -1 && errno == EAGAIN, "read of an empty pipe: expected EAGAIN, got %ld", n);
	fill(fd);
	n = write(fd, "x", 1);
	CHECK(n == -1 && errno == EAGAIN, "write to a full pipe: expected EAGAIN, got %ld", n);
	n = read(fd, buf, sizeof(buf));
	CHECK(n == CAPACITY, "read of a full pipe: expected 64, got %ld", n);
}

static void t_read(void)
{
	int fd = xopen(P0, 0);
	pid_t a, b;
	int i, st;

	drain(P0);
	a = reader("hello");
	must_sleep(a, "reader of an empty pipe");
	CHECK(write(fd, "hello", 5) == 5, "write failed");
	must_finish(a, "sleeping reader");

	/* two readers, one message: exactly one of them may return */
	a = reader(NULL);
	b = reader(NULL);
	must_sleep(a, "first reader");
	must_sleep(b, "second reader");
	CHECK(write(fd, "one", 3) == 3, "write failed");
	for (i = 0; i < LIMIT_MS; i++) {
		if (waitpid(a, &st, WNOHANG) == a)
			break;
		if (waitpid(b, &st, WNOHANG) == b) {
			b = a;
			break;
		}
		usleep(1000);
	}
	CHECK(i < LIMIT_MS, "data arrived, but neither reader woke up");
	CHECK(WIFEXITED(st) && !WEXITSTATUS(st), "the first reader failed");
	must_sleep(b, "other reader (nothing is left for it)");
	CHECK(write(fd, "two", 3) == 3, "write failed");
	must_finish(b, "other reader");
}

struct totals {
	atomic_long bytes, sum;
};

static void t_write(void)
{
	enum { N = 4, EACH = 32768 };
	struct totals *t = mmap(NULL, sizeof(*t), PROT_READ | PROT_WRITE,
				MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	long want = (long)N * EACH, sum = 0, last = 0;
	pid_t w[N], r[N], one;
	char buf[CAPACITY];
	int fd, i, idle;

	drain(P0);
	/* a writer that meets a full pipe sleeps until somebody reads */
	fd = xopen(P0, 0);
	fill(fd);
	one = fork();
	if (one == 0) {
		long n = write(fd, "x", 1);

		CHECK(n == 1, "blocking write returned %ld", n);
		exit(0);
	}
	must_sleep(one, "writer of a full pipe");
	CHECK(read(fd, buf, sizeof(buf)) == CAPACITY, "read failed");
	must_finish(one, "sleeping writer");
	drain(P0);

	for (i = 0; i < N; i++) {
		r[i] = fork();
		if (r[i] == 0) {
			int rfd = xopen(P0, 0);

			for (;;) {
				unsigned char in[23];
				long k, n = read(rfd, in, sizeof(in)), s = 0;

				CHECK(n > 0, "a blocking read returned %ld", n);
				for (k = 0; k < n; k++)
					s += in[k];
				atomic_fetch_add(&t->sum, s);
				atomic_fetch_add(&t->bytes, n);
			}
		}
	}
	for (i = 0; i < N; i++) {
		sum += (long)('A' + i) * EACH;
		w[i] = fork();
		if (w[i] == 0) {
			int wfd = xopen(P0, 0), left = EACH;
			char out[41];

			memset(out, 'A' + i, sizeof(out));
			while (left) {
				long n = write(wfd, out, left < 41 ? left : 41);

				CHECK(n > 0, "a blocking write returned %ld", n);
				left -= n;
			}
			exit(0);
		}
	}
	for (idle = 0; idle < 3000 && atomic_load(&t->bytes) < want; idle++) {
		usleep(1000);
		if (atomic_load(&t->bytes) != last)
			idle = 0;
		last = atomic_load(&t->bytes);
		for (i = 0; i < N; i++)
			CHECK(waitpid(r[i], NULL, WNOHANG) == 0, "a reader gave up");
	}
	CHECK(atomic_load(&t->bytes) == want, "stuck or wrong: %ld of %ld bytes arrived",
	      atomic_load(&t->bytes), want);
	for (i = 0; i < N; i++)
		must_finish(w[i], "writer");
	for (i = 0; i < N; i++)
		kill(r[i], SIGKILL);
	CHECK(atomic_load(&t->sum) == sum, "checksum: expected %ld, got %ld",
	      sum, atomic_load(&t->sum));
	printf("    4 writers, 4 readers: %ld bytes, checksum %ld\n", want, sum);
}

static volatile sig_atomic_t *handled;

static void on_usr1(int sig)
{
	*handled = 1;
}

/* A child sleeps in read() or write() and is then sent SIGUSR1. */
static void interrupted(int writing, int flags)
{
	struct sigaction sa = { .sa_handler = on_usr1, .sa_flags = flags };
	int fd = xopen(P0, 0), i;
	const char *who = writing ? "writer" : "reader";
	pid_t pid;

	drain(P0);
	if (writing)
		fill(fd);
	*handled = 0;
	sigaction(SIGUSR1, &sa, NULL);
	pid = fork();
	if (pid == 0) {
		char c = 'x';
		long n = writing ? write(fd, &c, 1) : read(fd, &c, 1);

		if (flags & SA_RESTART)
			CHECK(n == 1, "with SA_RESTART the call should go on, got %ld", n);
		else
			CHECK(n == -1 && errno == EINTR,
			      "interrupted call: expected EINTR, got %ld", n);
		exit(0);
	}
	must_sleep(pid, who);
	kill(pid, SIGUSR1);
	for (i = 0; i < LIMIT_MS && !*handled; i++)
		usleep(1000);
	CHECK(*handled, "the signal did not get through to the sleeping %s", who);
	if (flags & SA_RESTART) {
		char buf[CAPACITY];

		must_sleep(pid, who);
		if (writing)
			CHECK(read(fd, buf, sizeof(buf)) > 0, "read failed");
		else
			CHECK(write(fd, "y", 1) == 1, "write failed");
	}
	must_finish(pid, who);
}

static void t_signal(void)
{
	pid_t pid;

	handled = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	interrupted(0, 0);
	interrupted(0, SA_RESTART);
	interrupted(1, 0);
	interrupted(1, SA_RESTART);

	drain(P0);
	pid = reader(NULL);
	must_sleep(pid, "reader");
	kill(pid, SIGKILL);
	CHECK(wait_exit(pid) == 128 + SIGKILL, "SIGKILL did not end the sleeping reader");
}

/* A child sleeps in poll(); @act makes the pipe ready. */
static void poll_wakeup(short events, void (*act)(int fd), int fd)
{
	pid_t pid = fork();

	if (pid == 0) {
		struct pollfd p = { .fd = fd, .events = events };
		int n = poll(&p, 1, 10000);

		CHECK(n == 1 && (p.revents & events),
		      "poll returned %d, revents %#x", n, p.revents);
		exit(0);
	}
	must_sleep(pid, "poller");
	act(fd);
	must_finish(pid, events == POLLIN ? "poller waiting for POLLIN" :
					    "poller waiting for POLLOUT");
}

static void do_write(int fd)
{
	CHECK(write(fd, "z", 1) == 1, "write failed");
}

static void do_read(int fd)
{
	char buf[CAPACITY];

	CHECK(read(fd, buf, sizeof(buf)) > 0, "read failed");
}

static void t_poll(void)
{
	int fd0 = xopen(P0, O_NONBLOCK), fd1 = xopen(P1, O_NONBLOCK);
	struct pollfd p = { .fd = fd0, .events = POLLIN | POLLOUT };
	struct epoll_event ev = { .events = EPOLLIN }, got[2];
	int ep = epoll_create1(0), n;

	drain(P0);
	drain(P1);
	n = poll(&p, 1, 0);
	CHECK(n == 1 && p.revents == POLLOUT,
	      "empty pipe: expected only POLLOUT, got %#x", p.revents);
	do_write(fd0);
	n = poll(&p, 1, 0);
	CHECK(n == 1 && p.revents == (POLLIN | POLLOUT),
	      "expected POLLIN|POLLOUT, got %#x", p.revents);
	drain(P0);
	poll_wakeup(POLLIN, do_write, fd0);
	drain(P0);
	fill(fd0);
	p.revents = 0;
	n = poll(&p, 1, 0);
	CHECK(n == 1 && p.revents == POLLIN,
	      "full pipe: expected only POLLIN, got %#x", p.revents);
	poll_wakeup(POLLOUT, do_read, fd0);
	drain(P0);

	/* epoll on two devices: only the one with data is reported */
	ev.data.fd = fd0;
	CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, fd0, &ev), "epoll_ctl failed (no .poll?)");
	ev.data.fd = fd1;
	CHECK(!epoll_ctl(ep, EPOLL_CTL_ADD, fd1, &ev), "epoll_ctl failed");
	CHECK(epoll_wait(ep, got, 2, 0) == 0, "two empty pipes, but epoll reports an event");
	do_write(fd1);
	n = epoll_wait(ep, got, 2, LIMIT_MS);
	CHECK(n == 1 && got[0].data.fd == fd1, "expected one event, on pipe1; got %d", n);
	drain(P1);
}

/* Returns si_band of the next SIGIO, or 0 if none arrives. */
static long next_sigio(int ms)
{
	struct timespec ts = { .tv_sec = ms / 1000, .tv_nsec = ms % 1000 * 1000000L };
	siginfo_t si;
	sigset_t set;

	sigemptyset(&set);
	sigaddset(&set, SIGIO);
	if (sigtimedwait(&set, &si, &ts) != SIGIO)
		return 0;
	return si.si_band;
}

static void t_async(void)
{
	int fd = xopen(P0, O_NONBLOCK);
	sigset_t set;
	long band;

	drain(P0);
	sigemptyset(&set);
	sigaddset(&set, SIGIO);
	sigprocmask(SIG_BLOCK, &set, NULL);	/* collect it with sigtimedwait() */
	CHECK(!fcntl(fd, F_SETOWN, getpid()), "F_SETOWN failed");
	CHECK(!fcntl(fd, F_SETSIG, SIGIO), "F_SETSIG failed");
	CHECK(!fcntl(fd, F_SETFL, O_NONBLOCK | O_ASYNC), "F_SETFL failed");
	CHECK(fcntl(fd, F_GETFL) & O_ASYNC, "O_ASYNC did not stick: is .fasync set?");

	do_write(fd);
	band = next_sigio(1000);
	CHECK(band & POLLIN, "after write: expected SIGIO with POLLIN, si_band %#lx", band);
	do_read(fd);
	band = next_sigio(1000);
	CHECK(band & POLLOUT, "after read: expected SIGIO with POLLOUT, si_band %#lx", band);

	CHECK(!fcntl(fd, F_SETFL, O_NONBLOCK), "F_SETFL failed");
	do_write(fd);
	CHECK(!next_sigio(100), "SIGIO still arrives after O_ASYNC was cleared");
	drain(P0);
}

int main(int argc, char **argv)
{
	static const struct {
		const char *name;
		void (*fn)(void);
	} tests[] = {
		{ "nonblock", t_nonblock }, { "read", t_read }, { "write", t_write },
		{ "signal", t_signal }, { "poll", t_poll }, { "async", t_async },
	};
	unsigned int i;

	for (i = 0; argc > 1 && i < sizeof(tests) / sizeof(tests[0]); i++)
		if (!strcmp(argv[1], tests[i].name))
			return run_test(tests[i].fn);
	fprintf(stderr, "usage: pipetest nonblock|read|write|signal|poll|async\n");
	return 2;
}
