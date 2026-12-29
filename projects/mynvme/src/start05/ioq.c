// SPDX-License-Identifier: GPL-2.0
/* I/O queues exist only once admin commands have told the controller. */
#include "mynvme.h"

/*
 * TODO(8): mynvme_restart_io_queues(): create the queues again after a reset
 * TODO(9): module parameter poll_queues: queue pairs without interrupts
 */

/*
 * TODO(5): helpers for Set Features (number of queues), Create I/O CQ and SQ,
 * Delete I/O SQ and CQ.
 * TODO(6): one MSI-X vector; the CQ interrupts, and request_irq() for it
 * TODO(7): one queue pair and one vector per CPU
 */

int mynvme_setup_io_queues(struct mynvme_ctrl *ctrl)
{
	/* TODO(5): ask for one pair, allocate ctrl->io[0], create it */
	return 0;	/* no queue yet: ctrl->nr_io stays 0 */
}

void mynvme_remove_io_queues(struct mynvme_ctrl *ctrl)
{
	/* TODO(5): delete what was created, the SQ first */
}
