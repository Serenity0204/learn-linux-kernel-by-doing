// SPDX-License-Identifier: GPL-2.0
/*
 * Watches the openat() calls of one process through the sys_enter
 * tracepoint. The system call table is not touched.
 * Result: /sys/kernel/debug/openwatch
 */
#include <linux/debugfs.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/tracepoint.h>
#include <linux/uaccess.h>
#include <linux/unistd.h>
#include <asm/ptrace.h>

static int pid;
module_param(pid, int, 0600);
MODULE_PARM_DESC(pid, "process to watch (thread group id)");

static struct tracepoint *tp_sys_enter;
static struct dentry *file;

static DEFINE_SPINLOCK(lock);		/* protects opens and last_path */
static unsigned long opens;
static char last_path[128];

/*
 * A system call tracepoint: the probe runs in the caller's context with
 * preemption on, so it may take a page fault and read user memory.
 */
static void probe_sys_enter(void *data, struct pt_regs *regs, long id)
{
	const char __user *upath;
	char path[sizeof(last_path)];
	long len;

	if (id != __NR_openat || task_tgid_nr(current) != READ_ONCE(pid))
		return;

	/* The second argument of openat(). Still the user's pointer. */
	upath = (const char __user *)regs->regs[1];
	len = strncpy_from_user(path, upath, sizeof(path));
	if (len < 0)
		strscpy(path, "(bad address)");
	else
		path[sizeof(path) - 1] = '\0';

	spin_lock(&lock);
	opens++;
	strscpy(last_path, path);
	spin_unlock(&lock);
}

static int openwatch_show(struct seq_file *m, void *unused)
{
	spin_lock(&lock);
	seq_printf(m, "opens %lu\nlast %s\n", opens, last_path);
	spin_unlock(&lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(openwatch);

/* Tracepoints are found by name; sys_enter is not an exported symbol. */
static void find_sys_enter(struct tracepoint *tp, void *unused)
{
	if (!strcmp(tp->name, "sys_enter"))
		tp_sys_enter = tp;
}

static int __init openwatch_init(void)
{
	int ret;

	for_each_kernel_tracepoint(find_sys_enter, NULL);
	if (!tp_sys_enter)
		return -ENOENT;

	ret = tracepoint_probe_register(tp_sys_enter, probe_sys_enter, NULL);
	if (ret)
		return ret;

	file = debugfs_create_file("openwatch", 0400, NULL, NULL,
				   &openwatch_fops);
	return 0;
}

static void __exit openwatch_exit(void)
{
	debugfs_remove(file);
	tracepoint_probe_unregister(tp_sys_enter, probe_sys_enter, NULL);
	/* Wait until no CPU is still inside the probe: its code goes away. */
	tracepoint_synchronize_unregister();
}

module_init(openwatch_init);
module_exit(openwatch_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("watch openat() through a tracepoint");
