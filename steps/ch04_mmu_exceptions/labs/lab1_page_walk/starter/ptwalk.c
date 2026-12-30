// SPDX-License-Identifier: GPL-2.0
/* Lab 04/1: walk the arm64 page tables by hand. */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/pgtable.h>
#include <linux/pid.h>
#include <linux/rcupdate.h>
#include <linux/sched/mm.h>
#include <linux/uaccess.h>

#include <asm/sysreg.h>

#include "ptwalk.h"

/*
 * Step 1: cut a 48-bit address into four 9-bit indexes and a 12-bit offset:
 * fill req->idx[0..3] (level 0 first) and req->offset from req->va.
 */
static void split_address(struct ptw_req *req)
{
	/* TODO(1) */
}

/*
 * Steps 2 to 4. Read from the root table down and fill req: status, level,
 * present, desc[], pa and size (see ptwalk.h). mm is NULL for a kernel
 * address. A table descriptor leads to the next table; a block or page
 * descriptor ends the walk; an entry that is not valid ends it too.
 */
static void __maybe_unused walk(struct mm_struct *mm, pgd_t *pgdp,
				struct ptw_req *req)
{
	/* TODO(2): user pages. What keeps the last-level table alive? */
	/* TODO(3): all the ways the walk can end early */
}

/* Step 4: where is the root of the kernel tables? */
static void walk_kernel(struct ptw_req *req)
{
	/* TODO(4) */
}

/*
 * Steps 2, 3 and 5: find the task that req->pid names, take what keeps its
 * address space and its page tables in place, walk, give everything back.
 */
static int walk_user(struct ptw_req *req)
{
	/* TODO(2): find the mm and call walk() */
	/* TODO(3): addresses outside every VMA; which errno for which problem? */
	return 0;
}

static long ptwalk_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct ptw_req __user *uarg = (void __user *)arg;
	struct ptw_req req = {};
	u64 top;
	int ret = 0;

	if (cmd != PTW_IOC_WALK)
		return -ENOTTY;
	if (copy_from_user(&req.va, &uarg->va, sizeof(req.va)) ||
	    get_user(req.pid, &uarg->pid))
		return -EFAULT;

	/* TTBR0 translates 0000..., TTBR1 translates ffff...; nothing else */
	top = req.va >> 48;
	if (top != 0 && top != 0xffff)
		return -EINVAL;

	split_address(&req);
	if (top)
		walk_kernel(&req);
	else
		ret = walk_user(&req);
	if (ret)
		return ret;

	return copy_to_user(uarg, &req, sizeof(req)) ? -EFAULT : 0;
}

static const struct file_operations ptwalk_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = ptwalk_ioctl,
};

static struct miscdevice ptwalk_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ptwalk",
	.fops = &ptwalk_fops,
	.mode = 0600,	/* it shows physical addresses: root only */
};
module_misc_device(ptwalk_dev);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 04/1: walk the page tables by hand");
