// SPDX-License-Identifier: GPL-2.0
/*
 * Counts the write() calls of the processes named "work", per CPU.
 * The entry was just created, but the verifier does not know that: it wants
 * every pointer from a lookup to be tested before use.
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>

char LICENSE[] SEC("license") = "GPL";

struct {
	__uint(type, BPF_MAP_TYPE_PERCPU_HASH);
	__uint(max_entries, 16);
	__type(key, u32);
	__type(value, u64);
} writes SEC(".maps");

SEC("tracepoint/syscalls/sys_enter_write")
int count_write(void *ctx)
{
	char comm[16];
	u32 key = 0;
	u64 *n, zero = 0;

	bpf_get_current_comm(comm, sizeof(comm));
	if (bpf_strncmp(comm, sizeof(comm), "work"))
		return 0;

	bpf_map_update_elem(&writes, &key, &zero, BPF_NOEXIST);
	n = bpf_map_lookup_elem(&writes, &key);
	if (n)
		*n += 1;
	return 0;
}
