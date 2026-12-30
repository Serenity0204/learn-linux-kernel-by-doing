// SPDX-License-Identifier: GPL-2.0
/* Runs in the kernel, each time a process has exec'ed a new program. */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_core_read.h>
#include <bpf/bpf_tracing.h>
#include "spawnwatch.h"

char LICENSE[] SEC("license") = "GPL";

/* TODO(3): a hash map "execs": the key is a name (char[NAME_LEN]), the value a u64 */

/* TODO(4): a ring buffer map "events" */

SEC("tp_btf/sched_process_exec")
int BPF_PROG(on_exec, struct task_struct *p, pid_t old_pid,
	     struct linux_binprm *bprm)
{
	/* TODO(3): add 1 to the entry of the current command name in "execs" */

	/* TODO(4): send a struct event through "events"; the ppid is in p */

	return 0;
}
