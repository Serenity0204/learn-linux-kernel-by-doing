// SPDX-License-Identifier: GPL-2.0
/* The Identify command: asking what we are talking to. */
#include <linux/dma-mapping.h>
#include <linux/string.h>

#include "mynvme.h"

/*
 * TODO(4): fill serial, model, firmware, mdts, vwc, max_bytes, lba_shift and
 * nsze in ctrl. Suggested helpers:
 *   - one Identify command (cns, nsid, DMA address of a 4 KiB buffer)
 *   - parse struct nvme_id_ctrl
 *   - parse struct nvme_id_ns, refusing what we do not support
 */
int mynvme_identify(struct mynvme_ctrl *ctrl)
{
	/* returns success without asking: the fields stay empty */
	return 0;
}
