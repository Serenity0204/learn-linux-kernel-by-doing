/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Register accesses that the tests tamper with. Always use these for CAP, CC,
 * ASQ and the doorbells: the module parameter "inject" breaks one of them to
 * imitate a fault that the emulated controller does not produce by itself.
 */
#ifndef MYNVME_REGS_H
#define MYNVME_REGS_H

#include <linux/io-64-nonatomic-lo-hi.h>

#include "mynvme.h"

static inline u64 mynvme_read_cap(struct mynvme_ctrl *ctrl)
{
	if (mynvme_injected("gone"))	/* a removed device reads as all ones */
		return ~0ULL;
	return lo_hi_readq(ctrl->bar + NVME_REG_CAP);
}

static inline u32 mynvme_read_csts(struct mynvme_ctrl *ctrl)
{
	if (ctrl->gone)		/* a removed device reads as all ones */
		return ~0U;
	return readl(ctrl->bar + NVME_REG_CSTS);
}

static inline void mynvme_write_cc(struct mynvme_ctrl *ctrl, u32 cc)
{
	if (ctrl->gone)
		return;
	if (mynvme_injected("noready"))	/* the controller never sees EN=1 */
		cc &= ~NVME_CC_ENABLE;
	writel(cc, ctrl->bar + NVME_REG_CC);
}

static inline void mynvme_write_asq(struct mynvme_ctrl *ctrl, dma_addr_t addr)
{
	if (mynvme_injected("badasq"))	/* not page aligned */
		addr += 0x100;
	lo_hi_writeq(addr, ctrl->bar + NVME_REG_ASQ);
}

static inline void mynvme_ring_sq(struct mynvme_queue *q, u16 tail)
{
	if (q->ctrl->gone)
		return;
	/*
	 * The doorbell write gets lost: admin queue only, and only once probe
	 * is done (probe itself needs admin commands to work).
	 */
	if (!q->qid && q->ctrl->armed && mynvme_injected("nodb"))
		return;
	/* the same for an I/O queue */
	if (q->qid && q->ctrl->armed && mynvme_injected("noiodb"))
		return;
	writel(tail, q->sq_db);
}

static inline void mynvme_ring_cq(struct mynvme_queue *q, u16 head)
{
	writel(head, q->cq_db);
}

#endif
