/* SPDX-License-Identifier: GPL-2.0 */
#ifndef MYNVME_H
#define MYNVME_H

#include <linux/blk-mq.h>
#include <linux/dmapool.h>
#include <linux/interrupt.h>
#include <linux/mutex.h>
#include <linux/nvme.h>
#include <linux/pci.h>
#include <linux/scatterlist.h>
#include <linux/sizes.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>

/* entries in each admin queue */
#define MYNVME_AQ_DEPTH		32
/* the only namespace this driver handles */
#define MYNVME_NSID		1
/* the most data in one command, even if the controller would take more */
#define MYNVME_MAX_BYTES	SZ_256K
/* entries in each I/O queue; one stays empty, so 63 commands can be queued */
#define MYNVME_IOQ_DEPTH	64
/* I/O queue pairs; CPUs beyond this number share them */
#define MYNVME_MAX_IOQ		16
/* pieces of memory in one request: enough for MYNVME_MAX_BYTES in 4 KiB pages */
#define MYNVME_MAX_SEGS		64

struct mynvme_ctrl;

/* how often a request that timed out is sent again, after a reset */
#define MYNVME_MAX_RETRIES	1

/*
 * The state of the controller. LIVE <-> RESETTING; DEAD is final.
 *
 *   LIVE       requests go to the device
 *   RESETTING  reset_work is on it; it decides about every request in flight
 *   DEAD       given up: every request fails
 */
enum mynvme_state {
	MYNVME_LIVE,
	MYNVME_RESETTING,
	MYNVME_DEAD,
};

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
	u16 next_cid;		/* admin queue only; I/O uses blk-mq tags */
	bool dead;			/* gave up on a command */
	spinlock_t lock;		/* sq and sq_tail */

	/* I/O queues only */
	spinlock_t cq_lock;		/* cq, cq_head and phase */
	bool polled;			/* no interrupt: somebody has to look */
	u16 vector;			/* MSI-X vector of the CQ, if not polled */
	char name[16];			/* in /proc/interrupts */
};

/* what recovery has done since the driver was loaded: debugfs "stats" */
struct mynvme_stats {
	atomic_t timeouts;	/* times blk-mq called us about a request */
	atomic_t found_in_cq;	/* ... and it had completed after all */
	atomic_t aborts;	/* Abort commands sent */
	atomic_t resets;	/* resets that ended in a working controller */
	atomic_t requeued;	/* requests sent again after a reset */
	atomic_t failed;	/* requests ended with an error by a reset */
};

struct mynvme_ctrl {
	struct pci_dev *pdev;
	void __iomem *bar;		/* BAR0: the controller registers */
	u64 cap;
	u32 vs;
	u32 db_stride;			/* bytes between two doorbells */

	struct mynvme_queue admin;
	struct mutex admin_lock;	/* one admin command at a time */

	struct mynvme_queue io[MYNVME_MAX_IOQ];	/* qid 1 is io[0] */
	unsigned int nr_io;		/* how many of them exist */
	unsigned int nr_irq;		/* io[0..nr_irq-1] have interrupts */
	struct dma_pool *prp_pool;	/* one page each, for PRP lists */

	int state;			/* enum mynvme_state */
	struct work_struct reset_work;	/* reset, or clean up when DEAD */

	struct mynvme_stats stats;

	/* fault injection, in debugfs */
	atomic_t drop;			/* lose the next N I/O commands */
	atomic_t noirq;			/* ignore the next N interrupts */
	bool gone;			/* the controller ignores all writes */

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

	int instance;			/* 0 in mynvme0n1 */
	struct blk_mq_tag_set tagset;
	struct gendisk *disk;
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
int mynvme_ctrl_stop(struct mynvme_ctrl *ctrl);
void mynvme_ctrl_kill(struct mynvme_ctrl *ctrl);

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

/* ioq.c */
int mynvme_setup_io_queues(struct mynvme_ctrl *ctrl);
int mynvme_restart_io_queues(struct mynvme_ctrl *ctrl);
void mynvme_remove_io_queues(struct mynvme_ctrl *ctrl);

/* prp.c */
int mynvme_setup_prp(struct mynvme_ctrl *ctrl, struct nvme_command *cmd,
		     struct scatterlist *sgl, unsigned int len,
		     __le64 **list, dma_addr_t *list_dma);

/* io.c */
irqreturn_t mynvme_irq(int irq, void *data);
bool mynvme_reap(struct mynvme_queue *q);
void mynvme_reclaim_requests(struct mynvme_ctrl *ctrl);
int mynvme_disk_add(struct mynvme_ctrl *ctrl);
void mynvme_disk_remove(struct mynvme_ctrl *ctrl);

/* reset.c */
void mynvme_reset_work(struct work_struct *work);

/* debugfs.c */
void mynvme_submit_io(struct mynvme_queue *q, const struct nvme_command *cmd);
bool mynvme_lose_irq(struct mynvme_ctrl *ctrl);
void mynvme_debugfs_init(void);
void mynvme_debugfs_exit(void);
void mynvme_debugfs_add(struct mynvme_ctrl *ctrl);
void mynvme_debugfs_remove(struct mynvme_ctrl *ctrl);

#endif
