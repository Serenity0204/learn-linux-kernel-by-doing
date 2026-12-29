// SPDX-License-Identifier: GPL-2.0
/* Physical Region Pages: how a command tells the device where its data is. */
#include <linux/mm.h>

#include "mynvme.h"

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
	/* TODO(5): one page, two pages, or a list */
	*list = NULL;
	return -EOPNOTSUPP;
}
