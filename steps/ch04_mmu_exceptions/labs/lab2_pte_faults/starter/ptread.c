// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 04/2: hands the raw PTE of a user address to the test program.
 * Given complete; you do not change it. It deliberately uses a helper that
 * lab 04/1 forbids. apply_to_page_range() creates the page tables it needs,
 * so ask it only about addresses that have been used already.
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/pid.h>
#include <linux/sched/mm.h>
#include <linux/uaccess.h>

#include "ptread.h"

static int copy_pte(pte_t *ptep, unsigned long addr, void *data)
{
	*(u64 *)data = pte_val(READ_ONCE(*ptep));
	return 0;
}

static long ptread_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct ptread_req __user *uarg = (void __user *)arg;
	struct ptread_req req;
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *pid;
	u64 pte = 0;
	int ret;

	if (cmd != PTREAD_IOC_GET)
		return -ENOTTY;
	if (copy_from_user(&req, uarg, sizeof(req)))
		return -EFAULT;

	pid = find_get_pid(req.pid);
	task = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!task)
		return -ESRCH;
	mm = get_task_mm(task);
	put_task_struct(task);
	if (!mm)
		return -ESRCH;

	mmap_write_lock(mm);
	if (vma_lookup(mm, req.va))
		ret = apply_to_page_range(mm, req.va & PAGE_MASK, PAGE_SIZE,
					  copy_pte, &pte);
	else
		ret = -ENOENT;
	mmap_write_unlock(mm);
	mmput(mm);
	if (ret)
		return ret;

	return put_user(pte, &uarg->pte) ? -EFAULT : 0;
}

static const struct file_operations ptread_fops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = ptread_ioctl,
};

static struct miscdevice ptread_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "ptread",
	.fops = &ptread_fops,
	.mode = 0600,
};
module_misc_device(ptread_dev);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 04/2: read one PTE");
