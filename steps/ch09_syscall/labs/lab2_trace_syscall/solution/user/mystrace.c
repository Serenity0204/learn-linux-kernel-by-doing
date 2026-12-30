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
	struct ptrace_syscall_info info;
	unsigned long long nr = 0;
	int status, sig = 0;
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
	/* Mark system call stops with bit 7, to tell them from real SIGTRAPs. */
	ptrace(PTRACE_SETOPTIONS, pid, 0,
	       (void *)(PTRACE_O_TRACESYSGOOD | PTRACE_O_EXITKILL));

	for (;;) {
		ptrace(PTRACE_SYSCALL, pid, 0, (void *)(long)sig);
		if (waitpid(pid, &status, 0) < 0 || !WIFSTOPPED(status))
			break;
		sig = WSTOPSIG(status);
		if (sig != (SIGTRAP | 0x80)) {
			if (sig == SIGTRAP)
				sig = 0;	/* the stop after execve */
			continue;		/* pass other signals on */
		}
		sig = 0;
		if (ptrace(PTRACE_GET_SYSCALL_INFO, pid,
			   (void *)sizeof(info), &info) < 0)
			break;
		if (info.op == PTRACE_SYSCALL_INFO_ENTRY)
			nr = info.entry.nr;
		else if (info.op == PTRACE_SYSCALL_INFO_EXIT)
			fprintf(stderr, "nr=%llu ret=%lld\n", nr,
				(long long)info.exit.rval);
	}
	if (WIFEXITED(status))
		fprintf(stderr, "exit status %d\n", WEXITSTATUS(status));
	return 0;
}
