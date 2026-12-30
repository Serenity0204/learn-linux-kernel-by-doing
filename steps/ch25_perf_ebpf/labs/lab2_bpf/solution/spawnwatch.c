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

static int on_event(void *ctx, void *data, size_t len)
{
	const struct event *e = data;

	printf("exec pid=%d ppid=%d comm=%s\n", e->pid, e->ppid, e->comm);
	return 0;
}

static void print_counts(struct spawnwatch_bpf *skel)
{
	char key[NAME_LEN], next[NAME_LEN];
	char *prev = NULL;
	__u64 n;

	while (!bpf_map__get_next_key(skel->maps.execs, prev, next,
				      sizeof(next))) {
		if (!bpf_map__lookup_elem(skel->maps.execs, next, sizeof(next),
					  &n, sizeof(n), 0))
			printf("count %s %llu\n", next, (unsigned long long)n);
		memcpy(key, next, sizeof(key));
		prev = key;
	}
}

int main(int argc, char **argv)
{
	struct ring_buffer *rb = NULL;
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

	rb = ring_buffer__new(bpf_map__fd(skel->maps.events), on_event,
			      NULL, NULL);
	if (!rb)
		goto out;

	if (run(argv + 1))
		goto out;

	if (ring_buffer__consume(rb) < 0)
		goto out;

	print_counts(skel);
	err = 0;
out:
	ring_buffer__free(rb);
	spawnwatch_bpf__destroy(skel);
	return err;
}
