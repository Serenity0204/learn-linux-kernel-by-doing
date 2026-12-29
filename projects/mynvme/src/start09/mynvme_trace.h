/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Tracepoints: events/mynvme/ in tracefs. io.c defines CREATE_TRACE_POINTS
 * before it includes this file; TRACE_EVENT() then expands to the code.
 */
#undef TRACE_SYSTEM
#define TRACE_SYSTEM mynvme

#if !defined(MYNVME_TRACE_H) || defined(TRACE_HEADER_MULTI_READ)
#define MYNVME_TRACE_H

#include <linux/nvme.h>
#include <linux/tracepoint.h>

/*
 * TODO(9): two events.
 *   mynvme_setup: a command is about to be put into an SQ. The test expects
 *     "qid=%u tag=%u opcode=%#x slba=%llu bytes=%u control=%#x"
 *   mynvme_complete: a request ends.
 *     "qid=%u tag=%u status=%#x"
 */

#endif /* MYNVME_TRACE_H */

/* this file is not under include/trace/events */
#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE mynvme_trace
#include <trace/define_trace.h>
