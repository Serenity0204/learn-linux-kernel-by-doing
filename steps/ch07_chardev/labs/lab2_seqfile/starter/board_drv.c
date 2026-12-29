// SPDX-License-Identifier: GPL-2.0
/* Lab 07/2: a message board. It loads and does nothing yet: TODO(1) to TODO(5). */
#include <linux/cdev.h>
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define BOARD_NR	4	/* minors 0..3 */
#define BOARD_TEXT	64	/* longest message, with the final NUL */
#define BOARD_MAX	1000	/* most messages kept */

/* one message */
struct record {
	struct list_head node;
	unsigned int id;	/* 0, 1, 2, ... in the order of arrival */
	unsigned int minor;	/* which /dev/boardN it was written to */
	char text[BOARD_TEXT];
};

/* TODO(3): the list of messages, its lock and the counters */

/* TODO(1): the device number, the cdev and its file_operations */
/* TODO(3): .write, and the misc device boardctl */
/* TODO(4): seq_operations for /proc/board */
/* TODO(5): debugfs board/records */

static int __init board_init(void)
{
	/* TODO(1): alloc_chrdev_region(), cdev_alloc(), cdev_add() */
	/* TODO(2): class_create(), device_create() for each minor */
	/* TODO(3): misc_register() */
	/* TODO(4): /proc/board */
	/* TODO(5): debugfs */
	return 0;
}

static void __exit board_exit(void)
{
	/* undo everything, in the reverse order (all steps) */
}

module_init(board_init);
module_exit(board_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 07/2: cdev, misc and seq_file");
