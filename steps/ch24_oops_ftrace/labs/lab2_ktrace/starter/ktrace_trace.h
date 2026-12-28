/* SPDX-License-Identifier: GPL-2.0 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM ktrace

#if !defined(_KTRACE_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define _KTRACE_TRACE_H

#include <linux/tracepoint.h>

/* TODO(5): TRACE_EVENT(ktrace_alloc, ...) with pid, ptr, size, caller */

#endif /* _KTRACE_TRACE_H */

#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE ktrace_trace
#include <trace/define_trace.h>
