// SPDX-License-Identifier: GPL-2.0
/* Admin commands, one at a time, completion found by polling. */
#include "mynvme.h"

/* TODO(5): after a timeout, stop the controller with mynvme_ctrl_kill() */
int mynvme_admin_sync(struct mynvme_ctrl *ctrl, struct nvme_command *cmd,
		      u32 *result)
{
	/* TODO(3): submit, poll until the completion or a timeout */
	return -EOPNOTSUPP;
}
