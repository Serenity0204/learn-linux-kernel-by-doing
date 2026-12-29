// SPDX-License-Identifier: GPL-2.0
/* One read or write at a time, completion found by polling. */
#include <linux/dma-mapping.h>
#include <linux/iopoll.h>

#include "mynvme.h"

int mynvme_rw_sync(struct mynvme_ctrl *ctrl, bool write, u64 lba, u32 blocks,
		   struct scatterlist *sgl, int nents)
{
	/*
	 * TODO(5): map the scatterlist, build the command and its PRPs, submit
	 * it on ctrl->io[0], wait; on a timeout kill the controller before
	 * unmapping.
	 */
	return -EOPNOTSUPP;
}
