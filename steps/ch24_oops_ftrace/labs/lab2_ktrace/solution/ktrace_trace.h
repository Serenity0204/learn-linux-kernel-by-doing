/* SPDX-License-Identifier: GPL-2.0 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM ktrace

#if !defined(_KTRACE_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define _KTRACE_TRACE_H

#include <linux/tracepoint.h>

TRACE_EVENT(ktrace_alloc,

	TP_PROTO(pid_t pid, const void *ptr, size_t size,
		 unsigned long caller),

	TP_ARGS(pid, ptr, size, caller),

	TP_STRUCT__entry(
		__field(pid_t, pid)
		__field(const void *, ptr)
		__field(size_t, size)
		__field(unsigned long, caller)
	),

	TP_fast_assign(
		__entry->pid = pid;
		__entry->ptr = ptr;
		__entry->size = size;
		__entry->caller = caller;
	),

	TP_printk("pid=%d ptr=%p size=%zu caller=%pS", __entry->pid,
		  __entry->ptr, __entry->size, (void *)__entry->caller)
);

#endif /* _KTRACE_TRACE_H */

#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE ktrace_trace
#include <trace/define_trace.h>
