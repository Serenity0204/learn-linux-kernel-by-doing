// SPDX-License-Identifier: GPL-2.0
/* A very small strace: one line "nr=<number> ret=<value>" per system call. */
#include <signal.h>
#include <stdio.h>
#include <sys/ptrace.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <linux/ptrace.h>

int main(int argc, char **argv)
{
	int status;
	pid_t pid;

	if (argc < 2) {
		fprintf(stderr, "usage: mystrace program [arguments]\n");
		return 2;
	}
	pid = fork();
	if (pid == 0) {
		ptrace(PTRACE_TRACEME, 0, 0, 0);
		raise(SIGSTOP);		/* wait for the parent */
		execvp(argv[1], argv + 1);
		perror("execvp");
		_exit(127);
	}
	waitpid(pid, &status, 0);
	/*
	 * TODO(2): the child is stopped. Let it run from one system call stop
	 * to the next, ask what the call is with PTRACE_GET_SYSCALL_INFO, and
	 * print "nr=<number> ret=<value>" to stderr when it returns.
	 */
	kill(pid, SIGKILL);
	waitpid(pid, &status, 0);
	if (WIFEXITED(status))
		fprintf(stderr, "exit status %d\n", WEXITSTATUS(status));
	return 0;
}
