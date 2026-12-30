// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 18/1: what a child shares with its parent, and how it dies.
 * Every subcommand prints "name=value" lines that test.sh checks.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* Some helpers are unused until you have written the steps that call them. */
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"

#define STACK_SIZE (256 * 1024)

static void die(const char *what)
{
	perror(what);
	exit(1);
}

/* ---- what the child changes, and what the parent sees afterwards ---- */

static volatile int counter = 1;
static volatile int child_done;
static int data_fd;

static void on_usr1(int sig)
{
}

/* Runs in the child. It changes five things. */
static int child_work(void *unused)
{
	struct timespec ts = { .tv_nsec = 100 * 1000 * 1000 };
	struct sigaction sa = { .sa_handler = on_usr1 };
	char buf[4];

	counter = 2;				/* memory */
	if (read(data_fd, buf, 4) != 4)		/* the file offset */
		return 1;
	close(data_fd);				/* the descriptor table */
	if (chdir("/"))				/* the current directory */
		return 1;
	sigaction(SIGUSR1, &sa, NULL);		/* a signal handler */
	nanosleep(&ts, NULL);
	child_done = 1;
	return 0;
}

static void prepare(void)
{
	int fd;

	if (chdir("/tmp"))
		die("chdir /tmp");
	fd = open("data", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0 || write(fd, "0123456789", 10) != 10)
		die("write data");
	close(fd);
	data_fd = open("data", O_RDONLY);
	if (data_fd < 0)
		die("open data");
}

static void report(void)
{
	struct sigaction sa;
	off_t off = lseek(data_fd, 0, SEEK_CUR);
	char cwd[64];

	sigaction(SIGUSR1, NULL, &sa);
	if (!getcwd(cwd, sizeof(cwd)))
		die("getcwd");
	printf("counter=%d\n", counter);
	printf("fd_open=%d\n", off >= 0);
	if (off >= 0)
		printf("offset=%ld\n", (long)off);
	printf("cwd=%s\n", cwd);
	printf("handler=%d\n", sa.sa_handler == on_usr1);
}

/* ---- step 1: fork ---- */

static void run_fork(void)
{
	/*
	 * TODO(1): fork(). The child calls child_work() and leaves with
	 * _exit(); the parent waits for it.
	 */
}

/* ---- step 2: clone with flags of your choice ---- */

/* Returns child_done as it was when clone() returned in the parent. */
static int run_clone(int flags)
{
	/*
	 * TODO(2): run child_work() in a child made by clone(flags | SIGCHLD)
	 * on a stack of STACK_SIZE bytes that you mmap(). Read child_done as
	 * soon as clone() returns, then wait for the child and return what
	 * you read.
	 */
	return -1;
}

/* ---- step 3: a thread made by hand ---- */

static int thread_tid;		/* the kernel clears it when the thread is gone */
static int seen_pid, seen_tid;

static int thread_work(void *unused)
{
	/*
	 * TODO(3): store getpid() in seen_pid and gettid() in seen_tid, set
	 * counter to 2, and end this thread only.
	 */
	return 0;
}

static void run_thread(void)
{
	/*
	 * TODO(3): start thread_work() with clone() as a thread of this
	 * process. Print wait_fails= (does waitpid() on it fail with ECHILD?),
	 * wait for the thread to be gone without waitpid(), then print
	 * counter=, same_pid= and own_tid=.
	 */
}

/* ---- step 4: zombies ---- */

/*
 * The third field of /proc/<pid>/stat, or '-' if there is no such process.
 * X (EXIT_DEAD) counts as no process: the kernel is just removing it.
 */
static char state_of(pid_t pid)
{
	char path[64], line[256], *p;
	FILE *f;

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	f = fopen(path, "r");
	if (!f)
		return '-';
	p = fgets(line, sizeof(line), f);
	fclose(f);
	p = p ? strrchr(line, ')') : NULL;
	return p && p[2] != 'X' ? p[2] : '-';
}

static void run_zombie(void)
{
	/*
	 * TODO(4): three children.
	 *  a) exits with code 7. Wait until it is dead without reaping it,
	 *     print before_wait=<state_of()>, reap it, print after_wait= and
	 *     exit_code=.
	 *  b) sleeps in pause(). Kill it with SIGKILL and print killed_by=.
	 *  c) set SIGCHLD to SIG_IGN, fork a child that exits, call waitpid()
	 *     and print ignored_wait=ECHILD (or =status) and ignored_state=.
	 */
}

/* ---- step 5: orphans ---- */

static void run_orphan(int subreaper)
{
	/*
	 * TODO(5): make a child that makes a grandchild and exits at once.
	 * When the child has been reaped, let the grandchild call getppid()
	 * and send the answer back through a pipe. Then reap every other child
	 * that this process has now. If subreaper is set, call
	 * prctl(PR_SET_CHILD_SUBREAPER) first.
	 * Print new_parent=me|init|other and adopted=<number reaped at the end>.
	 */
}

/* ---- step 6: a daemon ---- */

/*
 * Returns 0 in the daemon, 1 in the process that called it. The caller must
 * be left with no child to wait for.
 */
static int daemonize(void)
{
	/*
	 * TODO(6): turn into a daemon. Return 0 in the daemon and 1 in the
	 * caller, which must be left with no child to wait for.
	 */
	return 1;
}

static void write_pidfile(const char *path)
{
	char tmp[256];
	FILE *f;

	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	f = fopen(tmp, "w");
	if (!f)
		exit(1);
	fprintf(f, "%d\n", getpid());
	fclose(f);
	rename(tmp, path);
}

static void run_daemon(const char *pidfile)
{
	if (pidfile[0] != '/') {
		fprintf(stderr, "the pid file needs an absolute path\n");
		exit(1);
	}
	if (daemonize() == 0) {
		write_pidfile(pidfile);
		for (;;)
			pause();
	}
	printf("leftover_children=%d\n", !(wait(NULL) < 0 && errno == ECHILD));
}

static const struct {
	const char *name;
	int flags;
} flag_sets[] = {
	{ "none",	0 },
	{ "vm",		CLONE_VM },
	{ "files",	CLONE_FILES },
	{ "fs",		CLONE_FS },
	{ "sighand",	CLONE_VM | CLONE_SIGHAND },
	{ "vfork",	CLONE_VM | CLONE_VFORK },
};

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";
	const char *arg = argc > 2 ? argv[2] : "";
	unsigned int i;
	int done;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (!strcmp(cmd, "fork")) {
		prepare();
		run_fork();
		report();
		return 0;
	}
	if (!strcmp(cmd, "clone")) {
		for (i = 0; i < sizeof(flag_sets) / sizeof(flag_sets[0]); i++) {
			if (strcmp(arg, flag_sets[i].name))
				continue;
			prepare();
			done = run_clone(flag_sets[i].flags);
			report();
			if (flag_sets[i].flags & CLONE_VFORK)
				printf("done_at_return=%d\n", done);
			return 0;
		}
	}
	if (!strcmp(cmd, "thread")) {
		run_thread();
		return 0;
	}
	if (!strcmp(cmd, "zombie")) {
		run_zombie();
		return 0;
	}
	if (!strcmp(cmd, "orphan")) {
		run_orphan(!strcmp(arg, "subreaper"));
		return 0;
	}
	if (!strcmp(cmd, "daemon") && argc > 2) {
		run_daemon(arg);
		return 0;
	}
	fprintf(stderr, "usage: %s fork|clone <flags>|thread|zombie|orphan|daemon <pidfile>\n",
		argv[0]);
	return 1;
}
