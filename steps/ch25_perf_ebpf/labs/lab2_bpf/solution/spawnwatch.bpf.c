// SPDX-License-Identifier: GPL-2.0
/* Runs in the kernel, each time a process has exec'ed a new program. */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_core_read.h>
#include <bpf/bpf_tracing.h>
#include "spawnwatch.h"

char LICENSE[] SEC("license") = "GPL";

/* how many times each program was exec'ed */
struct {
	__uint(type, BPF_MAP_TYPE_HASH);
	__uint(max_entries, 1024);
	__type(key, char[NAME_LEN]);
	__type(value, u64);
} execs SEC(".maps");

/* one record per exec, read by user space */
struct {
	__uint(type, BPF_MAP_TYPE_RINGBUF);
	__uint(max_entries, 64 * 1024);
} events SEC(".maps");

SEC("tp_btf/sched_process_exec")
int BPF_PROG(on_exec, struct task_struct *p, pid_t old_pid,
	     struct linux_binprm *bprm)
{
	char name[NAME_LEN] = {};
	struct event *e;
	u64 zero = 0, *n;

	bpf_get_current_comm(name, sizeof(name));
	/* create, then look up: two CPUs may see the same new name at once */
	bpf_map_update_elem(&execs, name, &zero, BPF_NOEXIST);
	n = bpf_map_lookup_elem(&execs, name);
	if (n)
		__sync_fetch_and_add(n, 1);

	e = bpf_ringbuf_reserve(&events, sizeof(*e), 0);
	if (!e)
		return 0;	/* the buffer is full: this event is lost */
	e->pid = p->tgid;
	e->ppid = BPF_CORE_READ(p, real_parent, tgid);
	__builtin_memcpy(e->comm, name, sizeof(e->comm));
	bpf_ringbuf_submit(e, 0);

	return 0;
}
