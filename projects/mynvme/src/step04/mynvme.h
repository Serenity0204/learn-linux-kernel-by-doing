/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MYNVME_H
#define MYNVME_H

#include <linux/mutex.h>
#include <linux/nvme.h>
#include <linux/pci.h>
#include <linux/sizes.h>
#include <linux/spinlock.h>

/* entries in each admin queue */
#define MYNVME_AQ_DEPTH		32
/* the only namespace this driver handles */
#define MYNVME_NSID		1
/* the most data in one command, even if the controller would take more */
#define MYNVME_MAX_BYTES	SZ_256K

struct mynvme_ctrl;

/* A submission queue and its completion queue, both in host memory. */
struct mynvme_queue {
	struct mynvme_ctrl *ctrl;
	u16 qid;
	u16 depth;

	struct nvme_command *sq;	/* written by us, read by the device */
	struct nvme_completion *cq;	/* written by the device, read by us */
	dma_addr_t sq_dma;		/* the addresses the device uses */
	dma_addr_t cq_dma;
	void __iomem *sq_db;		/* doorbells, in BAR0 */
	void __iomem *cq_db;

	u16 sq_tail;			/* next free SQ slot */
	u16 cq_head;			/* next CQ slot to look at */
	u8 phase;			/* phase bit of a new CQ entry */
	u16 next_cid;
	bool dead;			/* gave up on a command */
	spinlock_t lock;		/* sq and sq_tail */
};

struct mynvme_ctrl {
	struct pci_dev *pdev;
	void __iomem *bar;		/* BAR0: the controller registers */
	u64 cap;
	u32 vs;
	u32 db_stride;			/* bytes between two doorbells */

	struct mynvme_queue admin;
	struct mutex admin_lock;	/* one admin command at a time */

	/* from Identify Controller; the strings are not NUL terminated */
	char serial[20];
	char model[40];
	char firmware[8];
	u8 mdts;			/* as reported; 0: no limit */
	bool vwc;			/* has a volatile write cache */
	u32 max_bytes;			/* what we put in one command */

	/* from Identify Namespace */
	u32 lba_shift;			/* log2 of the block size */
	u64 nsze;			/* size in logical blocks */

	struct dentry *dir;		/* debugfs/mynvme/<pci name> */
	bool armed;			/* probe is over: see regs.h */
	/* what the last write to debugfs admin_cmd got */
	u32 dbg_status;
	u32 dbg_result;
	u32 dbg_ok;
};

/* pci.c */
bool mynvme_injected(const char *what);

/* ctrl.c */
int mynvme_ctrl_disable(struct mynvme_ctrl *ctrl);
int mynvme_ctrl_enable(struct mynvme_ctrl *ctrl);

/* queue.c */
int mynvme_queue_alloc(struct mynvme_ctrl *ctrl, struct mynvme_queue *q,
		       u16 qid, u16 depth);
void mynvme_queue_init(struct mynvme_queue *q);
void mynvme_submit(struct mynvme_queue *q, const struct nvme_command *cmd);
bool mynvme_poll_cqe(struct mynvme_queue *q, struct nvme_completion *cqe);

/* identify.c */
int mynvme_identify(struct mynvme_ctrl *ctrl);

/* admin.c: 0, a negative errno, or a positive NVMe status */
int mynvme_admin_sync(struct mynvme_ctrl *ctrl, struct nvme_command *cmd,
		      u32 *result);

/* debugfs.c */
void mynvme_debugfs_init(void);
void mynvme_debugfs_exit(void);
void mynvme_debugfs_add(struct mynvme_ctrl *ctrl);
void mynvme_debugfs_remove(struct mynvme_ctrl *ctrl);

#endif
