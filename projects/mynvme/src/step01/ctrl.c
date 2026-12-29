// SPDX-License-Identifier: GPL-2.0
/* Stopping and starting the controller: the CC / CSTS handshake. */
#include "mynvme.h"
#include "regs.h"

/*
 * TODO(8): read CSTS with mynvme_read_csts(); mynvme_ctrl_stop(); giving up on
 * a controller also has to end the requests in flight (reset_work)
 */

/* Waits until CSTS.RDY is what we asked for. */
static int mynvme_wait_ready(struct mynvme_ctrl *ctrl, bool ready)
{
	/* TODO(2): poll CSTS, with the timeout that CAP asks for */
	return -EOPNOTSUPP;
}

int mynvme_ctrl_disable(struct mynvme_ctrl *ctrl)
{
	/* TODO(2): clear CC.EN (with mynvme_write_cc), then wait */
	return mynvme_wait_ready(ctrl, false);
}

/* The controller must be disabled, and the admin queue allocated. */
int mynvme_ctrl_enable(struct mynvme_ctrl *ctrl)
{
	/* TODO(2): write AQA, ASQ (with mynvme_write_asq), ACQ, then CC */
	return mynvme_wait_ready(ctrl, true);
}

/*
 * TODO(5): mynvme_ctrl_kill(), moved here from mynvme_admin_sync(): the I/O
 * commands have to give up on the controller in the same way.
 */
