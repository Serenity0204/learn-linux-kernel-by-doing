// SPDX-License-Identifier: GPL-2.0
/* reject <command> [args...]: loads reject.bpf.o, runs the command, prints the sum over the CPUs */
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>
#include <bpf/libbpf.h>
#include <bpf/bpf.h>
#include "reject.skel.h"

int main(int argc, char **argv)
{
	int ncpu = libbpf_num_possible_cpus();
	struct reject_bpf *skel;
	unsigned long long sum = 0;
	__u64 values[64] = { 0 };
	__u32 key = 0;
	int i, err = 1;
	pid_t pid;

	if (argc < 2 || ncpu < 1 || ncpu > 64)
		return 2;
	skel = reject_bpf__open_and_load();	/* libbpf prints the verifier log */
	if (!skel)
		return 1;
	if (reject_bpf__attach(skel))
		goto out;
	pid = fork();
	if (!pid) {
		execvp(argv[1], argv + 1);
		_exit(127);
	}
	if (pid < 0 || waitpid(pid, NULL, 0) != pid)
		goto out;
	/* a per-CPU map gives one value for each CPU */
	if (!bpf_map__lookup_elem(skel->maps.writes, &key, sizeof(key),
				  values, ncpu * sizeof(values[0]), 0))
		for (i = 0; i < ncpu; i++)
			sum += values[i];
	printf("writes %llu\n", sum);
	err = 0;
out:
	reject_bpf__destroy(skel);
	return err;
}
