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

/* Step 1: cut a 48-bit address into four 9-bit indexes and a 12-bit offset. */
static void split_address(struct ptw_req *req)
{
	int level;

	for (level = 0; level < 4; level++)
		req->idx[level] = (req->va >> (39 - 9 * level)) & 0x1ff;
	req->offset = req->va & 0xfff;
}

static void record(struct ptw_req *req, int level, u64 desc, u32 status)
{
	req->level = level;
	req->desc[level] = desc;
	req->status = status;
}

static void leaf(struct ptw_req *req, unsigned long pfn, u64 size)
{
	req->status = PTW_MAPPED;
	req->size = size;
	req->pa = ((u64)pfn << PAGE_SHIFT) + (req->va & (size - 1));
}

/*
 * The last level. A user PTE table can be freed by another thread. RCU, taken
 * before the PMD was read, keeps that table allocated; its lock and a second
 * look at the PMD tell whether it is still in use. This is what
 * pte_offset_map_lock() does; modules cannot call that one.
 */
static bool walk_pte(struct mm_struct *mm, pmd_t *pmdp, pmd_t pmd,
		     struct ptw_req *req)
{
	spinlock_t *ptl = NULL;
	pte_t *ptep, pte;

	if (mm) {
		ptl = pte_lockptr(mm, &pmd);
		spin_lock(ptl);
		if (!pmd_same(pmd, pmdp_get_lockless(pmdp))) {
			spin_unlock(ptl);
			return false;	/* it changed under us: look again */
		}
	}

	ptep = pte_offset_kernel(&pmd, req->va);
	pte = __ptep_get(ptep);
	record(req, 3, pte_val(pte), PTW_NONE);
	req->present = pte_present(pte);
	if (pte_valid(pte))
		leaf(req, pte_pfn(pte), PAGE_SIZE);
	else if (!pte_none(pte))
		req->status = PTW_NOT_VALID;

	if (mm)
		spin_unlock(ptl);
	return true;
}

/* Level 2, and below it. The caller holds rcu_read_lock() for a user walk. */
static bool walk_pmd(struct mm_struct *mm, pmd_t *pmdp, struct ptw_req *req)
{
	pmd_t pmd = pmdp_get_lockless(pmdp);

	record(req, 2, pmd_val(pmd), PTW_NONE);
	if (pmd_none(pmd))
		return true;
	if (pmd_leaf(pmd) && pmd_valid(pmd)) {
		leaf(req, pmd_pfn(pmd), PMD_SIZE);
		return true;
	}
	/* a PROT_NONE block is still a "leaf" for Linux, but not valid */
	if (!pmd_present(pmd) || pmd_leaf(pmd)) {
		req->status = PTW_NOT_VALID;
		return true;
	}

	return walk_pte(mm, pmdp, pmd, req);
}

/*
 * From the root down. The names pgd, p4d, pud, pmd are those of the generic
 * code. This kernel is built for five levels, but the CPU only has four
 * (48 address bits), so the "pgd" is folded away: p4d is level 0.
 * mm is NULL for a kernel address.
 */
static void walk(struct mm_struct *mm, pgd_t *pgdp, struct ptw_req *req)
{
	p4d_t *p4dp, p4d;
	pud_t *pudp, pud;
	pmd_t *pmdp;
	bool done;

again:
	p4dp = p4d_offset(pgdp, req->va);
	p4d = p4dp_get(p4dp);
	record(req, 0, p4d_val(p4d), PTW_NONE);
	if (p4d_none(p4d))
		return;
	if (!p4d_present(p4d)) {
		req->status = PTW_NOT_VALID;
		return;
	}

	pudp = pud_offset(p4dp, req->va);
	pud = pudp_get(pudp);
	record(req, 1, pud_val(pud), PTW_NONE);
	if (pud_none(pud))
		return;
	if (!pud_present(pud)) {
		req->status = PTW_NOT_VALID;
		return;
	}
	if (pud_leaf(pud)) {
		if (pud_valid(pud))
			leaf(req, pud_pfn(pud), PUD_SIZE);
		else
			req->status = PTW_NOT_VALID;
		return;
	}

	pmdp = pmd_offset(pudp, req->va);
	/* from before the PMD is read until we are done with its PTE table */
	if (mm)
		rcu_read_lock();
	done = walk_pmd(mm, pmdp, req);
	if (mm)
		rcu_read_unlock();
	if (!done)
		goto again;
}

/* Step 4: the root of the kernel tables is in TTBR1_EL1, as a physical address. */
static void walk_kernel(struct ptw_req *req)
{
	u64 ttbr = read_sysreg(ttbr1_el1);
	pgd_t *pgd = __va(ttbr & GENMASK_ULL(47, 1));	/* no ASID, no CnP */

	walk(NULL, pgd_offset_pgd(pgd, req->va), req);
}

/*
 * Steps 2, 3 and 5. get_task_mm() keeps the mm alive; the mmap lock keeps the
 * VMAs, and with them the upper tables under their addresses, from being
 * removed. Outside a VMA that is not true, so do not walk there. A PTE table
 * can go away even so: see walk_pte().
 */
static int walk_user(struct ptw_req *req)
{
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *pid;
	int ret = 0;

	/* find_get_pid(), not find_vpid(): that one needs rcu_read_lock() */
	pid = find_get_pid(req->pid);
	task = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!task)
		return -ESRCH;
	mm = get_task_mm(task);
	put_task_struct(task);
	if (!mm)	/* a kernel thread, or it is exiting */
		return -ESRCH;

	if (mmap_read_lock_killable(mm)) {
		ret = -EINTR;
		goto out;
	}
	if (vma_lookup(mm, req->va))
		walk(mm, pgd_offset(mm, req->va), req);
	else
		req->status = PTW_NO_VMA;
	mmap_read_unlock(mm);
out:
	mmput(mm);
	return ret;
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
