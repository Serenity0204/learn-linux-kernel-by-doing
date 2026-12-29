/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/* The ioctl interface of /dev/worker, shared by the module and the tests. */
#ifndef WORKER_H
#define WORKER_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define WORK_MS_MAX	60000

struct work_args {
	__u32 input;		/* in */
	__u32 work_ms;		/* in: how long the job takes */
	__u32 timeout_ms;	/* in: how long to wait for it, 0 = no limit */
	__u32 result;		/* out: input * input */
};

struct work_stat {
	__u32 queued;		/* requests the worker has not taken yet */
	__u32 busy;		/* 1 while the worker has a request */
	__u32 live;		/* requests allocated and not yet freed */
};

#define WORK_SUBMIT	_IOWR('w', 1, struct work_args)
#define WORK_STOP	_IO('w', 2)
#define WORK_START	_IO('w', 3)
#define WORK_STAT	_IOR('w', 4, struct work_stat)

#endif
