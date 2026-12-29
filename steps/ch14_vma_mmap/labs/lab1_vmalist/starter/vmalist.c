// SPDX-License-Identifier: GPL-2.0
/*
 * vmalist: /proc/lkd_vmas lists the VMAs of another process.
 *
 *   write "PID"       then read: every VMA, in the format of /proc/PID/maps
 *   write "PID ADDR"  then read: only the VMA that contains ADDR (hex)
 */
#include <linux/fs.h>
#include <linux/module.h>
#include <linux/mm.h>
#include <linux/pid.h>
#include <linux/proc_fs.h>
#include <linux/sched/mm.h>
#include <linux/sched/task.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

/* One per open file: what the last write asked for. */
struct query {
	pid_t pid;
	bool one;		/* only the VMA that contains addr */
	unsigned long addr;
};

static void __maybe_unused show_vma(struct seq_file *m, struct vm_area_struct *vma)
{
	/*
	 * TODO(3): add the permissions and the file offset, as in
	 * /proc/PID/maps: "start-end rwxp 00000000" (offset as %08llx).
	 *
	 * TODO(4): then " major:minor inode" (%02x:%02x %lu) and the name:
	 * the file path, or [heap], [stack], [vdso], [vvar].
	 */
	seq_printf(m, "%08lx-%08lx\n", vma->vm_start, vma->vm_end);
}

/* Returns the mm of a process with a reference (drop it with mmput()). */
static struct mm_struct *mm_of_pid(pid_t nr)
{
	/* TODO(1): find the task, then take a reference on its mm */
	return ERR_PTR(-ESRCH);
}

static int vmas_show(struct seq_file *m, void *unused)
{
	struct query *q = m->private;
	struct mm_struct *mm;
	int ret = 0;

	if (!q->pid)
		return 0;
	mm = mm_of_pid(q->pid);
	if (IS_ERR(mm))
		return PTR_ERR(mm);

	if (q->one) {
		/* TODO(5): show only the VMA that contains q->addr, or -ENOENT */
		ret = -EINVAL;
	} else {
		/* TODO(2): call show_vma() for every VMA, under the right lock */
	}
	mmput(mm);
	return ret;
}

static ssize_t vmas_write(struct file *file, const char __user *ubuf,
			  size_t len, loff_t *ppos)
{
	struct seq_file *m = file->private_data;
	struct query *q = m->private;
	char buf[64];
	int pid, n;
	unsigned long addr;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';

	n = sscanf(buf, "%d %lx", &pid, &addr);
	if (n < 1 || pid <= 0)
		return -EINVAL;
	q->pid = pid;
	q->one = n == 2;
	q->addr = q->one ? addr : 0;
	return len;
}

static int vmas_open(struct inode *inode, struct file *file)
{
	struct query *q;
	int ret;

	q = kzalloc(sizeof(*q), GFP_KERNEL);
	if (!q)
		return -ENOMEM;
	ret = single_open(file, vmas_show, q);
	if (ret)
		kfree(q);
	return ret;
}

static int vmas_release(struct inode *inode, struct file *file)
{
	struct seq_file *m = file->private_data;

	kfree(m->private);
	return single_release(inode, file);
}

static const struct proc_ops vmas_ops = {
	.proc_open	= vmas_open,
	.proc_read	= seq_read,
	.proc_write	= vmas_write,
	.proc_lseek	= seq_lseek,
	.proc_release	= vmas_release,
};

static int __init vmalist_init(void)
{
	/* 0600: we skip the ptrace permission check that /proc/PID/maps does */
	if (!proc_create("lkd_vmas", 0600, NULL, &vmas_ops))
		return -ENOMEM;
	return 0;
}

static void __exit vmalist_exit(void)
{
	remove_proc_entry("lkd_vmas", NULL);
}

module_init(vmalist_init);
module_exit(vmalist_exit);

MODULE_DESCRIPTION("List the VMAs of a process");
MODULE_LICENSE("GPL");
