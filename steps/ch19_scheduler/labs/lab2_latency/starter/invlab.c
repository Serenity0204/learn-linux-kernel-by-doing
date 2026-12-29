// SPDX-License-Identifier: GPL-2.0
/*
 * The same three actors as user/inversion.c, as kernel threads.
 *
 *   echo 1 > /sys/kernel/debug/invlab/run
 *   cat /sys/kernel/debug/invlab/result
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/completion.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <uapi/linux/sched/types.h>

#define TARGET_CPU	1
#define PRIO_L		10
#define PRIO_M		20
#define PRIO_H		30
#define PRIO_DIRECTOR	40

struct actor {
	const char *name;
	int (*fn)(void *arg);
	int priority;
	struct task_struct *task;
	struct completion done;
};

static struct dentry *dir;
static DEFINE_MUTEX(run_lock);		/* one run at a time */
/* TODO(5): this lock does not lend priority. Use one that does. */
static DEFINE_MUTEX(lock);		/* the lock L and H fight for */
static struct completion l_has_lock;
static char order[128];
static DEFINE_SPINLOCK(order_lock);

static void note(const char *what)
{
	spin_lock(&order_lock);
	strlcat(order, " ", sizeof(order));
	strlcat(order, what, sizeof(order));
	spin_unlock(&order_lock);
}

/* Use about "ms" milliseconds of CPU, in small pieces. */
static void burn(int ms)
{
	int i;

	for (i = 0; i < ms * 10; i++)
		udelay(100);
}

/* A thread that has done its job waits here for kthread_stop(). */
static void finish(struct actor *a)
{
	complete(&a->done);
	set_current_state(TASK_IDLE);
	while (!kthread_should_stop()) {
		schedule();
		set_current_state(TASK_IDLE);
	}
	__set_current_state(TASK_RUNNING);
}

static int low_fn(void *arg)
{
	mutex_lock(&lock);
	note("L_lock");
	complete(&l_has_lock);
	burn(50);
	note("L_unlock");
	mutex_unlock(&lock);
	finish(arg);
	return 0;
}

static int high_fn(void *arg)
{
	note("H_wants");
	mutex_lock(&lock);
	note("H_lock");
	mutex_unlock(&lock);
	finish(arg);
	return 0;
}

static int medium_fn(void *arg)
{
	burn(300);
	note("M_done");
	finish(arg);
	return 0;
}

static struct actor actors[] = {
	{ .name = "L", .fn = low_fn, .priority = PRIO_L },
	{ .name = "H", .fn = high_fn, .priority = PRIO_H },
	{ .name = "M", .fn = medium_fn, .priority = PRIO_M },
};

static int make_fifo(struct task_struct *task, int priority)
{
	struct sched_attr attr = {
		.size		= sizeof(attr),
		.sched_policy	= SCHED_FIFO,
		.sched_priority	= priority,
	};

	return sched_setattr_nocheck(task, &attr);
}

static int director_fn(void *arg)
{
	int i;

	wake_up_process(actors[0].task);
	wait_for_completion(&l_has_lock);
	/* we are above H and M: they start when we go to sleep */
	wake_up_process(actors[1].task);
	wake_up_process(actors[2].task);
	for (i = 0; i < ARRAY_SIZE(actors); i++)
		wait_for_completion(&actors[i].done);
	finish(arg);
	return 0;
}

static int run_scenario(void)
{
	static struct actor director = { .name = "D", .fn = director_fn,
					 .priority = PRIO_DIRECTOR };
	int i, n, ret = 0;

	if (!cpu_online(TARGET_CPU))
		return -ENODEV;

	order[0] = '\0';
	init_completion(&l_has_lock);
	for (n = 0; n <= ARRAY_SIZE(actors); n++) {
		struct actor *a = n < ARRAY_SIZE(actors) ? &actors[n] : &director;

		init_completion(&a->done);
		a->task = kthread_create(a->fn, a, "invlab/%s", a->name);
		if (IS_ERR(a->task)) {
			ret = PTR_ERR(a->task);
			goto stop;
		}
		kthread_bind(a->task, TARGET_CPU);
		ret = make_fifo(a->task, a->priority);
		if (ret) {
			n++;
			goto stop;
		}
	}
	wake_up_process(director.task);
	wait_for_completion(&director.done);
stop:
	for (i = 0; i < n; i++)
		kthread_stop(i < ARRAY_SIZE(actors) ? actors[i].task :
						      director.task);
	return ret;
}

static ssize_t run_write(struct file *file, const char __user *buf,
			 size_t len, loff_t *ppos)
{
	int ret;

	mutex_lock(&run_lock);
	ret = run_scenario();
	mutex_unlock(&run_lock);
	return ret ? ret : len;
}

static const struct file_operations run_fops = {
	.owner = THIS_MODULE,
	.write = run_write,
};

static int result_show(struct seq_file *m, void *unused)
{
	mutex_lock(&run_lock);
	seq_printf(m, "order:%s\n", order);
	mutex_unlock(&run_lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(result);

static int __init invlab_init(void)
{
	dir = debugfs_create_dir("invlab", NULL);
	debugfs_create_file("run", 0200, dir, NULL, &run_fops);
	debugfs_create_file("result", 0444, dir, NULL, &result_fops);
	return 0;
}

static void __exit invlab_exit(void)
{
	debugfs_remove(dir);
}

module_init(invlab_init);
module_exit(invlab_exit);
MODULE_DESCRIPTION("Lab 19/2: priority inversion in the kernel");
MODULE_LICENSE("GPL");
