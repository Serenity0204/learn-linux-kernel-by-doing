/* SPDX-License-Identifier: GPL-2.0 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM oopsdemo

#if !defined(_OOPSDEMO_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define _OOPSDEMO_TRACE_H

#include <linux/tracepoint.h>

TRACE_EVENT(oopsdemo_work,

	TP_PROTO(int id, size_t len),

	TP_ARGS(id, len),

	TP_STRUCT__entry(
		__field(int, id)
		__field(size_t, len)
	),

	TP_fast_assign(
		__entry->id = id;
		__entry->len = len;
	),

	TP_printk("id=%d len=%zu", __entry->id, __entry->len)
);

#endif /* _OOPSDEMO_TRACE_H */

#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE oopsdemo_trace
#include <trace/define_trace.h>
