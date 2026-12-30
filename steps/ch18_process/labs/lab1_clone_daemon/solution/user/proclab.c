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
	pid_t pid = fork();

	if (pid < 0)
		die("fork");
	if (pid == 0)
		_exit(child_work(NULL));
	if (waitpid(pid, NULL, 0) != pid)
		die("waitpid");
}

/* ---- step 2: clone with flags of your choice ---- */

/* Returns child_done as it was when clone() returned in the parent. */
static int run_clone(int flags)
{
	char *stack;
	pid_t pid;
	int done, status;

	stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
		     MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
	if (stack == MAP_FAILED)
		die("mmap");
	/* The stack grows down: pass its top. */
	pid = clone(child_work, stack + STACK_SIZE, flags | SIGCHLD, NULL);
	if (pid < 0)
		die("clone");
	done = child_done;
	if (waitpid(pid, &status, 0) != pid || status)
		die("waitpid");
	munmap(stack, STACK_SIZE);
	return done;
}

/* ---- step 3: a thread made by hand ---- */

static int thread_tid;		/* the kernel clears it when the thread is gone */
static int seen_pid, seen_tid;

static int thread_work(void *unused)
{
	seen_pid = syscall(SYS_getpid);
	seen_tid = syscall(SYS_gettid);
	counter = 2;
	/* Only this thread ends; returning would end the whole process. */
	syscall(SYS_exit, 0);
	return 0;
}

static void run_thread(void)
{
	int flags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND |
		    CLONE_THREAD | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
	char *stack;
	pid_t tid;
	int v;

	stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
		     MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
	if (stack == MAP_FAILED)
		die("mmap");
	tid = clone(thread_work, stack + STACK_SIZE, flags, NULL,
		    &thread_tid, NULL, &thread_tid);
	if (tid < 0)
		die("clone");
	printf("wait_fails=%d\n",
	       waitpid(tid, NULL, __WALL) < 0 && errno == ECHILD);
	/* Sleep until the word is 0: this is what pthread_join() does. */
	while ((v = __atomic_load_n(&thread_tid, __ATOMIC_ACQUIRE)) != 0)
		syscall(SYS_futex, &thread_tid, FUTEX_WAIT, v, NULL, NULL, 0);
	munmap(stack, STACK_SIZE);
	printf("counter=%d\n", counter);
	printf("same_pid=%d\n", seen_pid == getpid());
	printf("own_tid=%d\n", seen_tid == tid && tid != getpid());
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
	siginfo_t info;
	pid_t pid;
	int status;

	pid = fork();
	if (pid < 0)
		die("fork");
	if (pid == 0)
		_exit(7);
	/* Sleep until the child is dead, but leave it unreaped. */
	if (waitid(P_PID, pid, &info, WEXITED | WNOWAIT))
		die("waitid");
	printf("before_wait=%c\n", state_of(pid));
	if (waitpid(pid, &status, 0) != pid)
		die("waitpid");
	printf("after_wait=%c\n", state_of(pid));
	printf("exit_code=%d\n", WIFEXITED(status) ? WEXITSTATUS(status) : -1);

	pid = fork();
	if (pid < 0)
		die("fork");
	if (pid == 0) {
		pause();
		_exit(0);
	}
	kill(pid, SIGKILL);
	if (waitpid(pid, &status, 0) != pid)
		die("waitpid");
	printf("killed_by=%d\n", WIFSIGNALED(status) ? WTERMSIG(status) : -1);

	/* Say that exit statuses are of no interest: no zombie is made. */
	signal(SIGCHLD, SIG_IGN);
	pid = fork();
	if (pid < 0)
		die("fork");
	if (pid == 0)
		_exit(0);
	printf("ignored_wait=%s\n",
	       waitpid(pid, NULL, 0) < 0 && errno == ECHILD ? "ECHILD" : "status");
	printf("ignored_state=%c\n", state_of(pid));
}

/* ---- step 5: orphans ---- */

static void run_orphan(int subreaper)
{
	int go[2], answer[2], others = 0;
	pid_t child, grandchild, ppid;
	char c = 0;

	if (subreaper && prctl(PR_SET_CHILD_SUBREAPER, 1, 0, 0, 0))
		die("prctl");
	if (pipe(go) || pipe(answer))
		die("pipe");
	child = fork();
	if (child < 0)
		die("fork");
	if (child == 0) {
		grandchild = fork();
		if (grandchild < 0)
			die("fork");
		if (grandchild == 0) {
			/* Ask only when the parent is certainly gone. */
			close(go[1]);
			if (read(go[0], &c, 1) != 1)
				_exit(1);
			ppid = getppid();
			if (write(answer[1], &ppid, sizeof(ppid)) != sizeof(ppid))
				_exit(1);
			_exit(0);
		}
		_exit(0);
	}
	if (waitpid(child, NULL, 0) != child)
		die("waitpid");
	if (write(go[1], &c, 1) != 1 ||
	    read(answer[0], &ppid, sizeof(ppid)) != sizeof(ppid))
		die("pipe");
	/* Reap whatever else has become a child of this process. */
	while (wait(NULL) > 0)
		others++;
	printf("new_parent=%s\n",
	       ppid == getpid() ? "me" : ppid == 1 ? "init" : "other");
	printf("adopted=%d\n", others);
}

/* ---- step 6: a daemon ---- */

/*
 * Returns 0 in the daemon, 1 in the process that called it. The caller must
 * be left with no child to wait for.
 */
static int daemonize(void)
{
	pid_t pid;
	int fd, max;

	fflush(NULL);		/* or buffered output is written twice */
	pid = fork();
	if (pid < 0)
		die("fork");
	if (pid > 0) {
		if (waitpid(pid, NULL, 0) != pid)
			die("waitpid");
		return 1;
	}
	/* The child leads no process group, so it may start a session. */
	if (setsid() < 0)
		die("setsid");
	pid = fork();
	if (pid < 0)
		die("fork");
	if (pid > 0)
		_exit(0);
	/* The grandchild is not a session leader: it can get no terminal. */
	if (chdir("/"))
		die("chdir");
	umask(0);
	fd = open("/dev/null", O_RDWR);
	if (fd < 0)
		die("open /dev/null");
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	max = sysconf(_SC_OPEN_MAX);
	for (fd = 3; fd < max; fd++)
		close(fd);
	return 0;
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
