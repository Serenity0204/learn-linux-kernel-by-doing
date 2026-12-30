// SPDX-License-Identifier: GPL-2.0
/*
 * spawnwatch <command> [args...]: loads the BPF program, runs the command,
 * then prints what the BPF program saw. Because the command starts after the
 * program is attached and everything is read after it has ended, nothing is
 * missed and nothing depends on timing.
 */
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>
#include "spawnwatch.h"
#include "spawnwatch.skel.h"

static int run(char **argv)
{
	int status;
	pid_t pid = fork();

	if (pid < 0)
		return -1;
	if (!pid) {
		execvp(argv[0], argv);
		perror(argv[0]);
		_exit(127);
	}
	return waitpid(pid, &status, 0) == pid ? 0 : -1;
}

/* TODO(4): a callback for the ring buffer that prints "exec pid=%d ppid=%d comm=%s" */

/* TODO(3): print "count <name> <number>" for every entry of the map "execs" */
static void print_counts(struct spawnwatch_bpf *skel)
{
}

int main(int argc, char **argv)
{
	struct spawnwatch_bpf *skel;
	int err = 1;

	if (argc < 2) {
		fprintf(stderr, "usage: spawnwatch <command> [args...]\n");
		return 2;
	}
	/* open, load (this is where the verifier runs) and attach */
	skel = spawnwatch_bpf__open_and_load();
	if (!skel)
		return 1;
	if (spawnwatch_bpf__attach(skel))
		goto out;

	/* TODO(4): create the ring buffer reader before the command runs */

	if (run(argv + 1))
		goto out;

	/* TODO(4): consume what is in the ring buffer */

	print_counts(skel);
	err = 0;
out:
	spawnwatch_bpf__destroy(skel);
	return err;
}
