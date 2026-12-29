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

static void show_vma(struct seq_file *m, struct vm_area_struct *vma)
{
	struct file *file = vma->vm_file;
	unsigned long long off = 0;
	unsigned long ino = 0;
	const char *name = NULL;
	dev_t dev = 0;

	if (file) {
		struct inode *inode = file_inode(file);

		dev = inode->i_sb->s_dev;
		ino = inode->i_ino;
		off = (unsigned long long)vma->vm_pgoff << PAGE_SHIFT;
	}

	seq_printf(m, "%08lx-%08lx %c%c%c%c %08llx %02x:%02x %lu",
		   vma->vm_start, vma->vm_end,
		   vma->vm_flags & VM_READ ? 'r' : '-',
		   vma->vm_flags & VM_WRITE ? 'w' : '-',
		   vma->vm_flags & VM_EXEC ? 'x' : '-',
		   vma->vm_flags & VM_MAYSHARE ? 's' : 'p',
		   off, MAJOR(dev), MINOR(dev), ino);

	if (file) {
		seq_putc(m, ' ');
		seq_path(m, &file->f_path, "\n");
		seq_putc(m, '\n');
		return;
	}
	/* special mappings such as [vdso] know their own name */
	if (vma->vm_ops && vma->vm_ops->name)
		name = vma->vm_ops->name(vma);
	if (!name && vma_is_initial_heap(vma))
		name = "[heap]";
	if (!name && vma_is_initial_stack(vma))
		name = "[stack]";
	if (name)
		seq_printf(m, " %s", name);
	seq_putc(m, '\n');
}

/* Returns the mm of a process with a reference (drop it with mmput()). */
static struct mm_struct *mm_of_pid(pid_t nr)
{
	struct task_struct *task;
	struct mm_struct *mm;
	struct pid *pid;

	pid = find_get_pid(nr);
	if (!pid)
		return ERR_PTR(-ESRCH);
	task = get_pid_task(pid, PIDTYPE_PID);
	put_pid(pid);
	if (!task)
		return ERR_PTR(-ESRCH);
	mm = get_task_mm(task);		/* NULL for a kernel thread or a zombie */
	put_task_struct(task);
	return mm ?: ERR_PTR(-EINVAL);
}

static int vmas_show(struct seq_file *m, void *unused)
{
	struct query *q = m->private;
	struct vm_area_struct *vma;
	struct mm_struct *mm;
	int ret = 0;

	if (!q->pid)
		return 0;
	mm = mm_of_pid(q->pid);
	if (IS_ERR(mm))
		return PTR_ERR(mm);

	if (mmap_read_lock_killable(mm)) {
		ret = -EINTR;
		goto out_put;
	}
	if (q->one) {
		vma = vma_lookup(mm, q->addr);
		if (vma)
			show_vma(m, vma);
		else
			ret = -ENOENT;
	} else {
		VMA_ITERATOR(vmi, mm, 0);

		for_each_vma(vmi, vma)
			show_vma(m, vma);
	}
	mmap_read_unlock(mm);
out_put:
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
