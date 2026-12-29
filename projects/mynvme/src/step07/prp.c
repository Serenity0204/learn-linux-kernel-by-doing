// SPDX-License-Identifier: GPL-2.0
/* Physical Region Pages: how a command tells the device where its data is. */
#include <linux/mm.h>

#include "mynvme.h"

/* A position in a DMA mapped scatterlist. */
struct mynvme_cursor {
	struct scatterlist *sg;
	dma_addr_t addr;	/* of the next byte */
	unsigned int avail;	/* bytes left in this segment */
};

static void mynvme_advance(struct mynvme_cursor *c, unsigned int bytes)
{
	c->addr += bytes;
	c->avail -= bytes;
	if (!c->avail) {
		c->sg = sg_next(c->sg);
		if (c->sg) {
			c->addr = sg_dma_address(c->sg);
			c->avail = sg_dma_len(c->sg);
		}
	}
}

/*
 * Fills PRP1 and PRP2 of cmd for len bytes of data. Only the first segment
 * may start inside a page, and only the last may end inside one.
 *
 * The data may need a list; then *list is set and the caller gives it back to
 * ctrl->prp_pool when the command is done. Otherwise *list is NULL.
 */
int mynvme_setup_prp(struct mynvme_ctrl *ctrl, struct nvme_command *cmd,
		     struct scatterlist *sgl, unsigned int len,
		     __le64 **list, dma_addr_t *list_dma)
{
	struct mynvme_cursor c = {
		.sg = sgl,
		.addr = sg_dma_address(sgl),
		.avail = sg_dma_len(sgl),
	};
	unsigned int first = PAGE_SIZE - offset_in_page(c.addr);
	unsigned int i = 0;

	*list = NULL;
	/* PRP1 may point anywhere; it describes the rest of that page */
	cmd->common.dptr.prp1 = cpu_to_le64(c.addr);
	cmd->common.dptr.prp2 = 0;
	if (len <= first)
		return 0;
	len -= first;
	mynvme_advance(&c, first);

	/* every further address has to be the start of a page */
	if (WARN_ON_ONCE(offset_in_page(c.addr)))
		return -EINVAL;
	/* exactly one more page: PRP2 is that page */
	if (len <= PAGE_SIZE) {
		cmd->common.dptr.prp2 = cpu_to_le64(c.addr);
		return 0;
	}

	/* more: PRP2 is the address of a list of pages */
	if (WARN_ON_ONCE(len > PAGE_SIZE / sizeof(__le64) * PAGE_SIZE))
		return -EINVAL;	/* would need chained lists */
	*list = dma_pool_alloc(ctrl->prp_pool, GFP_ATOMIC, list_dma);
	if (!*list)
		return -ENOMEM;
	cmd->common.dptr.prp2 = cpu_to_le64(*list_dma);
	for (;;) {
		if (WARN_ON_ONCE(offset_in_page(c.addr)))
			goto bad;
		(*list)[i++] = cpu_to_le64(c.addr);
		if (len <= PAGE_SIZE)
			return 0;
		len -= PAGE_SIZE;
		mynvme_advance(&c, PAGE_SIZE);
	}
bad:
	dma_pool_free(ctrl->prp_pool, *list, *list_dma);
	*list = NULL;
	return -EINVAL;
}
