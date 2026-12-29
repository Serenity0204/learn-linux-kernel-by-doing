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

#define MAX_TASKS 1024
#define CMD_LEN 64

/* ---- three sleepers ---- */

static const struct {
	const char *name;
	int state;
} kinds[] = {
	{ "lkd_s", TASK_INTERRUPTIBLE },
	{ "lkd_d", TASK_UNINTERRUPTIBLE },
	{ "lkd_i", TASK_IDLE },
};

static struct task_struct *sleepers[ARRAY_SIZE(kinds)];

/* Sleeps in the state given by data until somebody stops the thread. */
static int sleeper(void *data)
{
	int state = (long)data;

	for (;;) {
		/* Set the state first, then look: no wakeup can be lost. */
		set_current_state(state);
		if (kthread_should_stop())
			break;
		schedule();
	}
	__set_current_state(TASK_RUNNING);
	return 0;
}

static void stop_sleepers(void)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(kinds); i++) {
		if (sleepers[i])
			kthread_stop(sleepers[i]);
		sleepers[i] = NULL;
	}
}

static int start_sleepers(void)
{
	struct task_struct *t;
	int i;

	for (i = 0; i < ARRAY_SIZE(kinds); i++) {
		t = kthread_run(sleeper, (void *)(long)kinds[i].state, "%s",
				kinds[i].name);
		if (IS_ERR(t)) {
			stop_sleepers();
			return PTR_ERR(t);
		}
		sleepers[i] = t;
	}
	return 0;
}

/* ---- /proc/lkd_ps ---- */

/*
 * Resident memory of a process in KiB. The leader may have exited and given
 * up its mm while other threads still use it, so ask each thread. The caller
 * holds rcu_read_lock().
 */
static unsigned long rss_kib(struct task_struct *p)
{
	struct task_struct *t;
	unsigned long pages = 0;
	bool found = false;

	if (p->flags & PF_KTHREAD)
		return 0;
	for_each_thread(p, t) {
		task_lock(t);		/* t->mm cannot go away now */
		if (t->mm) {
			pages = get_mm_rss(t->mm);
			found = true;
		}
		task_unlock(t);
		if (found)
			break;
	}
	return pages << (PAGE_SHIFT - 10);
}

static int ps_show(struct seq_file *m, void *unused)
{
	char comm[TASK_COMM_LEN];
	struct task_struct *p;

	seq_puts(m, "  PID  PPID S THR     RSS NAME\n");
	rcu_read_lock();
	for_each_process(p) {
		bool kthread = p->flags & PF_KTHREAD;

		get_task_comm(comm, p);
		seq_printf(m, "%5d %5d %c %3d %7lu %s%s%s\n",
			   task_pid_nr(p), task_ppid_nr(p),
			   task_state_to_char(p), get_nr_threads(p),
			   rss_kib(p), kthread ? "[" : "", comm,
			   kthread ? "]" : "");
	}
	rcu_read_unlock();
	return 0;
}

/* ---- /proc/lkd_cmd ---- */

/* Prints one process. May sleep: the command line is in user memory. */
static void show_cmdline(struct seq_file *m, struct task_struct *p)
{
	unsigned long start, end;
	char comm[TASK_COMM_LEN];
	char buf[CMD_LEN];
	struct mm_struct *mm;
	int i, len = 0;

	mm = get_task_mm(p);	/* NULL for kernel threads and the dead */
	if (mm) {
		spin_lock(&mm->arg_lock);
		start = mm->arg_start;
		end = mm->arg_end;
		spin_unlock(&mm->arg_lock);
		len = min_t(unsigned long, end - start, sizeof(buf) - 1);
		len = access_process_vm(p, start, buf, len, 0);
		mmput(mm);
	}
	/* The arguments are separated by NUL bytes. */
	while (len > 0 && !buf[len - 1])
		len--;
	for (i = 0; i < len; i++)
		if (!buf[i])
			buf[i] = ' ';
	buf[len] = '\0';

	if (len)
		seq_printf(m, "%5d %s\n", task_pid_nr(p), buf);
	else
		seq_printf(m, "%5d [%s]\n", task_pid_nr(p),
			   get_task_comm(comm, p));
}

static int cmd_show(struct seq_file *m, void *unused)
{
	struct task_struct **tasks, *p;
	int i, n = 0;

	tasks = kvmalloc_array(MAX_TASKS, sizeof(*tasks), GFP_KERNEL);
	if (!tasks)
		return -ENOMEM;

	/* First pass, no sleeping: take a reference on every process. */
	rcu_read_lock();
	for_each_process(p) {
		if (n == MAX_TASKS)
			break;
		tasks[n++] = get_task_struct(p);
	}
	rcu_read_unlock();

	/* Second pass: the task_structs stay, whether the tasks do or not. */
	for (i = 0; i < n; i++) {
		show_cmdline(m, tasks[i]);
		put_task_struct(tasks[i]);
		cond_resched();
	}
	kvfree(tasks);
	return 0;
}

/* ---- module ---- */

static int __init ps_init(void)
{
	int ret = -ENOMEM;

	if (!proc_create_single("lkd_ps", 0444, NULL, ps_show))
		return ret;
	if (!proc_create_single("lkd_cmd", 0400, NULL, cmd_show))
		goto err_ps;
	ret = start_sleepers();
	if (ret)
		goto err_cmd;
	return 0;

err_cmd:
	remove_proc_entry("lkd_cmd", NULL);
err_ps:
	remove_proc_entry("lkd_ps", NULL);
	return ret;
}

static void __exit ps_exit(void)
{
	remove_proc_entry("lkd_cmd", NULL);
	remove_proc_entry("lkd_ps", NULL);
	stop_sleepers();
}

module_init(ps_init);
module_exit(ps_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 18/2: kernel threads and a walk over the task list");
