// SPDX-License-Identifier: GPL-2.0
/*
 * Recovering the controller. All of it happens in one work item, so there is
 * never a second reset next to it. The work runs after the state has left
 * LIVE: RESETTING (a request timed out) or DEAD (given up).
 */
#include <linux/blkdev.h>

#include "mynvme.h"

/*
 * TODO(8): mynvme_reset_work(): quiesce, stop the controller, honour what did
 * complete, enable it again, requeue or fail every request in flight exactly
 * once, create the I/O queues again.
 * TODO(9): polled queues have no interrupt to wait for.
 * TODO(10): count the resets that worked.
 */
