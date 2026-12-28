// SPDX-License-Identifier: GPL-2.0
/* Lab 07/1: /dev/fifo0, a small pipe made of 64 bytes of kernel memory. */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/uaccess.h>

#include "fifo_ioctl.h"

#define FIFO_SIZE	64

/* TODO(1): a counter of open files, open() and release(), a miscdevice */

/* TODO(2): a 64 byte buffer, read() and write() */

/* TODO(3): replace the buffer with a KFIFO */

/* TODO(4): a mutex around every access to the KFIFO */

/* TODO(5): unlocked_ioctl() */

/* TODO(6): sysfs attributes "len" and "capacity" */

static int __init fifo_init(void)
{
	/* TODO(1): register the misc device */
	pr_info("fifo0: loaded\n");
	return 0;
}

static void __exit fifo_exit(void)
{
	/* TODO(1): undo what fifo_init() did */
	pr_info("fifo0: unloaded\n");
}

module_init(fifo_init);
module_exit(fifo_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("A tiny pipe-like character device");
