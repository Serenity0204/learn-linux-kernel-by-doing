// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 18/2: three kernel threads, and a small ps inside the kernel.
 * /proc/lkd_ps walks the task list without sleeping; /proc/lkd_cmd has to
 * sleep, so it holds references instead of the RCU read lock.
 */
#include <linux/init.h>
#include <linux/kthread.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/rcupdate.h>
#include <linux/sched/mm.h>
#include <linux/sched/signal.h>
#include <linux/sched/task.h>
#include <linux/seq_file.h>
#include <linux/slab.h>

/* ---- three sleepers ---- */

/*
 * TODO(1): three kernel threads, "lkd_s", "lkd_d" and "lkd_i", that sleep in
 * TASK_INTERRUPTIBLE, TASK_UNINTERRUPTIBLE and TASK_IDLE until the module is
 * removed. Start them in ps_init() and stop them in ps_exit().
 */

/* ---- /proc/lkd_ps ---- */

static int ps_show(struct seq_file *m, void *unused)
{
	seq_puts(m, "  PID  PPID S THR     RSS NAME\n");
	/*
	 * TODO(2): one line per process, "%5d %5d %c %3d %7lu %s": pid, parent
	 * pid, state letter, number of threads, RSS in KiB (0 until step 3)
	 * and name, with [] around the names of kernel threads.
	 *
	 * TODO(3): fill in the RSS column, also for a process whose main thread
	 * has exited.
	 */
	return 0;
}

/* ---- /proc/lkd_cmd ---- */

static int cmd_show(struct seq_file *m, void *unused)
{
	/*
	 * TODO(4): "%5d %s" per process: pid and command line, or [name] if
	 * there is no command line. Reading user memory sleeps.
	 */
	return 0;
}

/* ---- module ---- */

static int __init ps_init(void)
{
	int ret = -ENOMEM;

	/* TODO(1): start the kernel threads */
	if (!proc_create_single("lkd_ps", 0444, NULL, ps_show))
		return ret;
	if (!proc_create_single("lkd_cmd", 0400, NULL, cmd_show))
		goto err_ps;
	return 0;

err_ps:
	remove_proc_entry("lkd_ps", NULL);
	return ret;
}

static void __exit ps_exit(void)
{
	remove_proc_entry("lkd_cmd", NULL);
	remove_proc_entry("lkd_ps", NULL);
	/* TODO(1): stop the kernel threads */
}

module_init(ps_init);
module_exit(ps_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 18/2: kernel threads and a walk over the task list");
