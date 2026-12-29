// SPDX-License-Identifier: GPL-2.0
/* Small experiments for chapter 18: lifedemo count|buffer|exec|killable|signal */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static int *born;	/* shared by all the processes */

static void arrive(void)
{
	__atomic_add_fetch(born, 1, __ATOMIC_RELAXED);
}

/* fork() that counts the children. */
static pid_t counted_fork(void)
{
	pid_t pid = fork();

	if (pid == 0)
		arrive();
	return pid;
}

/* Only the first process gets here, and only when all others are gone. */
static void result(pid_t first, const char *what)
{
	while (wait(NULL) > 0)
		;
	if (getpid() != first)
		_exit(0);
	printf("%-32s %d processes\n", what, *born);
	*born = 1;
}

static void count(void)
{
	pid_t first = getpid();
	int i;

	born = mmap(NULL, 4096, PROT_READ | PROT_WRITE,
		    MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	*born = 1;
	for (i = 0; i < 3; i++)
		counted_fork();
	result(first, "for (i = 0; i < 3; i++) fork();");

	(void)((counted_fork() && counted_fork()) || counted_fork());
	result(first, "fork() && fork() || fork();");
}

/* What is still in stdio's buffer is copied by fork(), like all memory. */
static void buffer(void)
{
	printf("before fork; ");
	if (fork() == 0)
		return;
	wait(NULL);
}

static void show(const char *path, const char *prefix)
{
	char line[256];
	FILE *f = fopen(path, "r");

	while (f && fgets(line, sizeof(line), f))
		if (!strncmp(line, prefix, strlen(prefix)))
			fputs(line, stdout);
	if (f)
		fclose(f);
}

/* The same process before and after execve(). */
static void do_exec(void)
{
	int keep, drop;

	printf("pid=%d\n", getpid());
	show("/proc/self/status", "Name:");
	keep = open("/dev/null", O_RDONLY);
	drop = open("/dev/null", O_RDONLY);
	dup3(keep, 100, 0);
	dup3(drop, 101, O_CLOEXEC);
	close(keep);
	close(drop);
	fflush(stdout);
	execl("/bin/sh", "sh", "-c",
	      "echo after execve: pid=$$; grep Name: /proc/$$/status;"
	      "echo fd 100: $(readlink /proc/$$/fd/100 || echo closed);"
	      "echo fd 101: $(readlink /proc/$$/fd/101 || echo closed)", NULL);
	perror("execl");
}

/*
 * vfork() leaves the parent asleep until the child execs or exits. Look at
 * that sleep from the child, then kill the sleeper.
 */
static void killable(void)
{
	char path[64];
	int status;
	pid_t mid = fork();

	if (mid == 0) {
		if (vfork() == 0) {
			usleep(100 * 1000);
			snprintf(path, sizeof(path), "/proc/%d/status",
				 getppid());
			show(path, "State:");
			fflush(stdout);
			kill(getppid(), SIGKILL);
			_exit(0);
		}
		_exit(0);
	}
	waitpid(mid, &status, 0);
	printf("parent was killed by signal %d\n",
	       WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}

static volatile sig_atomic_t got_usr1, got_rt;

/* A handler only counts: most of the C library must not be called here. */
static void on_signal(int sig)
{
	if (sig == SIGUSR1)
		got_usr1++;
	else
		got_rt++;
}

/* Queue while blocked, look at what is pending, then let it all in. */
static void signals(void)
{
	struct sigaction sa = { .sa_handler = on_signal };
	sigset_t set, old;
	int i;

	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGRTMIN, &sa, NULL);
	sigemptyset(&set);
	sigaddset(&set, SIGUSR1);
	sigaddset(&set, SIGRTMIN);
	sigprocmask(SIG_BLOCK, &set, &old);
	for (i = 0; i < 3; i++) {
		kill(getpid(), SIGUSR1);	/* to the process */
		raise(SIGRTMIN);		/* to this thread */
	}
	show("/proc/self/status", "SigPnd:");
	show("/proc/self/status", "ShdPnd:");
	sigprocmask(SIG_SETMASK, &old, NULL);
	printf("sent 3 SIGUSR1, handled %d\n", (int)got_usr1);
	printf("sent 3 SIGRTMIN, handled %d\n", (int)got_rt);
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";

	if (!strcmp(cmd, "count"))
		count();
	else if (!strcmp(cmd, "buffer"))
		buffer();
	else if (!strcmp(cmd, "exec"))
		do_exec();
	else if (!strcmp(cmd, "killable"))
		killable();
	else if (!strcmp(cmd, "signal"))
		signals();
	else
		fprintf(stderr, "usage: %s count|buffer|exec|killable|signal\n",
			argv[0]);
	return 0;
}
