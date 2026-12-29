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

/* a command is about to be put into an SQ */
TRACE_EVENT(mynvme_setup,
	    TP_PROTO(u16 qid, const struct nvme_command *cmd,
		     unsigned int bytes),
	    TP_ARGS(qid, cmd, bytes),
	    TP_STRUCT__entry(
		    __field(u16, qid)
		    __field(u16, tag)
		    __field(u8, opcode)
		    __field(u64, slba)
		    __field(u32, bytes)
		    __field(u16, control)
	    ),
	    TP_fast_assign(
		    __entry->qid = qid;
		    __entry->tag = cmd->common.command_id;
		    __entry->opcode = cmd->common.opcode;
		    __entry->slba = le64_to_cpu(cmd->rw.slba);
		    __entry->bytes = bytes;
		    __entry->control = le16_to_cpu(cmd->rw.control);
	    ),
	    TP_printk("qid=%u tag=%u opcode=%#x slba=%llu bytes=%u control=%#x",
		      __entry->qid, __entry->tag, __entry->opcode,
		      __entry->slba, __entry->bytes, __entry->control)
);

/* a request ends */
TRACE_EVENT(mynvme_complete,
	    TP_PROTO(u16 qid, u16 tag, u16 status),
	    TP_ARGS(qid, tag, status),
	    TP_STRUCT__entry(
		    __field(u16, qid)
		    __field(u16, tag)
		    __field(u16, status)
	    ),
	    TP_fast_assign(
		    __entry->qid = qid;
		    __entry->tag = tag;
		    __entry->status = status;
	    ),
	    TP_printk("qid=%u tag=%u status=%#x",
		      __entry->qid, __entry->tag, __entry->status)
);

#endif /* MYNVME_TRACE_H */

/* this file is not under include/trace/events */
#undef TRACE_INCLUDE_PATH
#define TRACE_INCLUDE_PATH .
#undef TRACE_INCLUDE_FILE
#define TRACE_INCLUDE_FILE mynvme_trace
#include <trace/define_trace.h>
