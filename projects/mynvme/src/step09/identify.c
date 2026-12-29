// SPDX-License-Identifier: GPL-2.0
/* The Identify command: asking what we are talking to. */
#include <linux/dma-mapping.h>
#include <linux/string.h>

#include "mynvme.h"

/* One Identify: the device writes 4 KiB to the DMA address "dma". */
static int mynvme_identify_cns(struct mynvme_ctrl *ctrl, u8 cns, u32 nsid,
			       dma_addr_t dma)
{
	struct nvme_command cmd = {};
	int ret;

	cmd.identify.opcode = nvme_admin_identify;
	cmd.identify.cns = cns;
	cmd.identify.nsid = cpu_to_le32(nsid);
	/* a page aligned buffer of one page needs only PRP1 */
	cmd.identify.dptr.prp1 = cpu_to_le64(dma);
	ret = mynvme_admin_sync(ctrl, &cmd, NULL);
	if (ret)
		dev_err(&ctrl->pdev->dev, "Identify (CNS %u) failed: %d\n",
			cns, ret);
	return ret > 0 ? -EIO : ret;
}

static void mynvme_parse_ctrl(struct mynvme_ctrl *ctrl,
			      const struct nvme_id_ctrl *id)
{
	/* MDTS counts in the minimum page size of CAP, as a power of two */
	unsigned int shift = id->mdts + NVME_CAP_MPSMIN(ctrl->cap) + 12;

	memcpy(ctrl->serial, id->sn, sizeof(ctrl->serial));
	memcpy(ctrl->model, id->mn, sizeof(ctrl->model));
	memcpy(ctrl->firmware, id->fr, sizeof(ctrl->firmware));
	ctrl->mdts = id->mdts;
	ctrl->vwc = id->vwc & NVME_CTRL_VWC_PRESENT;
	ctrl->max_bytes = MYNVME_MAX_BYTES;
	/* 0 means no limit; a large value must not overflow the shift */
	if (id->mdts && shift < 32)
		ctrl->max_bytes = min_t(u32, 1U << shift, MYNVME_MAX_BYTES);
}

static int mynvme_parse_ns(struct mynvme_ctrl *ctrl,
			   const struct nvme_id_ns *id)
{
	struct device *dev = &ctrl->pdev->dev;
	/* which of the LBA formats the namespace is formatted with */
	const struct nvme_lbaf *lbaf =
		&id->lbaf[id->flbas & NVME_NS_FLBAS_LBA_MASK];

	/* an inactive namespace ID reads as all zeroes */
	if (!id->nsze) {
		dev_err(dev, "namespace %u does not exist\n", MYNVME_NSID);
		return -ENODEV;
	}
	/* 512 bytes or one page; no metadata next to the data */
	if (lbaf->ds < 9 || lbaf->ds > PAGE_SHIFT || lbaf->ms) {
		dev_err(dev, "LBA format not supported: shift %u, metadata %u\n",
			lbaf->ds, le16_to_cpu(lbaf->ms));
		return -ENODEV;
	}
	ctrl->lba_shift = lbaf->ds;
	ctrl->nsze = le64_to_cpu(id->nsze);
	return 0;
}

int mynvme_identify(struct mynvme_ctrl *ctrl)
{
	struct device *dev = &ctrl->pdev->dev;
	dma_addr_t dma;
	void *buf;
	int ret;

	buf = dma_alloc_coherent(dev, NVME_IDENTIFY_DATA_SIZE, &dma,
				 GFP_KERNEL);
	if (!buf)
		return -ENOMEM;

	ret = mynvme_identify_cns(ctrl, NVME_ID_CNS_CTRL, 0, dma);
	if (ret)
		goto out;
	mynvme_parse_ctrl(ctrl, buf);

	ret = mynvme_identify_cns(ctrl, NVME_ID_CNS_NS, MYNVME_NSID, dma);
	if (ret)
		goto out;
	ret = mynvme_parse_ns(ctrl, buf);
out:
	/*
	 * Freeing is safe even after a timeout: mynvme_admin_sync() does not
	 * return before the controller has been stopped.
	 */
	dma_free_coherent(dev, NVME_IDENTIFY_DATA_SIZE, buf, dma);
	return ret;
}
