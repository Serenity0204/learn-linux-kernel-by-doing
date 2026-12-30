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

static struct dentry *file;

static DEFINE_SPINLOCK(lock);		/* protects opens and last_path */
static unsigned long opens;
static char last_path[128];

/*
 * A system call tracepoint: the probe runs in the caller's context with
 * preemption on, so it may take a page fault and read user memory.
 */
static void __maybe_unused probe_sys_enter(void *data, struct pt_regs *regs, long id)
{
	/*
	 * TODO(4): if this is openat() of the watched process, copy the path
	 * (the second argument), count the call and remember the path.
	 */
}

static int openwatch_show(struct seq_file *m, void *unused)
{
	spin_lock(&lock);
	seq_printf(m, "opens %lu\nlast %s\n", opens, last_path);
	spin_unlock(&lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(openwatch);

static int __init openwatch_init(void)
{
	/* TODO(4): find the tracepoint "sys_enter" and register the probe. */
	file = debugfs_create_file("openwatch", 0400, NULL, NULL,
				   &openwatch_fops);
	return 0;
}

static void __exit openwatch_exit(void)
{
	debugfs_remove(file);
	/* TODO(4): take the probe away, safely. */
}

module_init(openwatch_init);
module_exit(openwatch_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("watch openat() through a tracepoint");
