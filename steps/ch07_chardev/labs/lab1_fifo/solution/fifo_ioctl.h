/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Shared by the driver and by user programs: the ioctl "ABI" of /dev/fifo0.
 * You do not need to change this file. Read it in step 5.
 */
#ifndef FIFO_IOCTL_H
#define FIFO_IOCTL_H

#include <linux/ioctl.h>

#define FIFO_IOC_MAGIC		0xE9

/* kernel -> user: number of bytes waiting in the FIFO */
#define FIFO_IOC_GET_LEN	_IOR(FIFO_IOC_MAGIC, 1, int)
/* no argument: throw away everything in the FIFO */
#define FIFO_IOC_CLEAR		_IO(FIFO_IOC_MAGIC, 2)

#endif
