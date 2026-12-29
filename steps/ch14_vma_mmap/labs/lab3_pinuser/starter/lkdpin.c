// SPDX-License-Identifier: GPL-2.0
/*
 * lkdpin: /dev/lkdpin writes into user memory from the kernel without
 * copy_to_user(): it pins the pages and maps them into the kernel.
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

#include "lkdpin.h"

/* A pinned user buffer. A suggestion; change it as you like. */
struct pinned {
	struct page **pages;
	unsigned long npages;
	void *vaddr;		/* kernel address of the first user byte */
	size_t len;
};

/* One per open file: the registered buffer, if any. */
struct pin_file {
	struct mutex lock;	/* protects the fields below */
	struct pinned buf;	/* buf.pages is NULL when nothing is registered */
	/* TODO(5): you will need to remember whose memory you charged */
};

static long pin_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct lkdp_buf req;

	switch (cmd) {
	case LKDP_FILL:
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		/*
		 * TODO(1): work out which pages the buffer touches, pin them,
		 * unpin them, return the number of pages.
		 * TODO(2): between the two, write req.value into the buffer
		 * through a kernel mapping (vmap).
		 * TODO(3): bad lengths, bad addresses, pages that cannot be
		 * pinned: fail cleanly, leave nothing pinned.
		 */
		return -ENOTTY;
	/*
	 * TODO(4): LKDP_REGISTER, LKDP_POKE, LKDP_UNREGISTER: keep the pages
	 * pinned in pin_file. Do not forget the program that never calls
	 * UNREGISTER.
	 *
	 * TODO(5): charge the pinned pages to the process (account_locked_vm).
	 */
	default:
		return -ENOTTY;
	}
}

static int pin_open(struct inode *inode, struct file *file)
{
	struct pin_file *pf = kzalloc(sizeof(*pf), GFP_KERNEL);

	if (!pf)
		return -ENOMEM;
	mutex_init(&pf->lock);
	file->private_data = pf;
	return 0;
}

/* the last close, also when the program crashed: nothing may stay pinned */
static int pin_release(struct inode *inode, struct file *file)
{
	struct pin_file *pf = file->private_data;

	/* TODO(4): release what is still registered */
	mutex_destroy(&pf->lock);
	kfree(pf);
	return 0;
}

static const struct file_operations pin_fops = {
	.owner		= THIS_MODULE,
	.open		= pin_open,
	.release	= pin_release,
	.unlocked_ioctl	= pin_ioctl,
};

static struct miscdevice pin_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "lkdpin",
	.fops	= &pin_fops,
	.mode	= 0600,
};
module_misc_device(pin_misc);

MODULE_DESCRIPTION("Pin user pages and write into them");
MODULE_LICENSE("GPL");
