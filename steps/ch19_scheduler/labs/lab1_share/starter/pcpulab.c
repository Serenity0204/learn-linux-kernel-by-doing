// SPDX-License-Identifier: GPL-2.0
/*
 * Per-CPU counters that several threads update.
 *
 *   echo 2 > /sys/kernel/debug/pcpulab/run	two threads on every CPU
 *   cat /sys/kernel/debug/pcpulab/result
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/completion.h>
#include <linux/cpu.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/percpu.h>
#include <linux/sched.h>
#include <linux/seq_file.h>
#include <linux/slab.h>

#define LOOPS		5000	/* increments per thread */
#define MAX_THREADS	4	/* per CPU */

struct worker {
	struct task_struct *task;
	struct completion done;
};

static struct dentry *dir;
static DEFINE_MUTEX(run_lock);
static unsigned long expected;
/* TODO(3): one counter per CPU */

/*
 * Stands for any update that takes more than one step: read the old value,
 * work on it for a while, write the new one.
 */
static void __maybe_unused slow_increment(unsigned long *value)
{
	unsigned long old = READ_ONCE(*value);

	udelay(20);
	WRITE_ONCE(*value, old + 1);
}

static void count_one(void)
{
	/*
	 * TODO(3): call slow_increment() on the counter of this CPU.
	 * TODO(4): step 4 shows that something is still missing here.
	 */
}

static void reset_counts(void)
{
	/* TODO(3): set the counter of every possible CPU to zero */
}

static unsigned long read_count(int cpu)
{
	/* TODO(3): return the counter of CPU "cpu" */
	return 0;
}

static int worker_fn(void *arg)
{
	struct worker *w = arg;
	int i;

	for (i = 0; i < LOOPS; i++) {
		count_one();
		cond_resched();
	}
	complete(&w->done);

	/* stay around until the creator has called kthread_stop() */
	set_current_state(TASK_IDLE);
	while (!kthread_should_stop()) {
		schedule();
		set_current_state(TASK_IDLE);
	}
	__set_current_state(TASK_RUNNING);
	return 0;
}

/* Starts "per_cpu_threads" threads on every online CPU and waits for them. */
static int run_workers(unsigned int per_cpu_threads)
{
	unsigned int cpu, i, n = 0, max;
	struct worker *workers;
	int ret = 0;

	max = num_possible_cpus() * per_cpu_threads;
	workers = kcalloc(max, sizeof(*workers), GFP_KERNEL);
	if (!workers)
		return -ENOMEM;

	cpus_read_lock();
	reset_counts();
	for_each_online_cpu(cpu) {
		for (i = 0; i < per_cpu_threads; i++) {
			struct worker *w = &workers[n];

			init_completion(&w->done);
			w->task = kthread_create(worker_fn, w, "pcpulab/%u:%u",
						 cpu, i);
			if (IS_ERR(w->task)) {
				ret = PTR_ERR(w->task);
				goto stop;
			}
			kthread_bind(w->task, cpu);
			n++;
		}
	}
	expected = (unsigned long)n * LOOPS;
	for (i = 0; i < n; i++)
		wake_up_process(workers[i].task);
	for (i = 0; i < n; i++)
		wait_for_completion(&workers[i].done);
stop:
	for (i = 0; i < n; i++)
		kthread_stop(workers[i].task);
	cpus_read_unlock();
	kfree(workers);
	return ret;
}

static ssize_t run_write(struct file *file, const char __user *buf,
			 size_t len, loff_t *ppos)
{
	unsigned int threads;
	int ret;

	ret = kstrtouint_from_user(buf, len, 0, &threads);
	if (ret)
		return ret;
	if (!threads || threads > MAX_THREADS)
		return -EINVAL;

	mutex_lock(&run_lock);
	ret = run_workers(threads);
	mutex_unlock(&run_lock);
	return ret ? ret : len;
}

static const struct file_operations run_fops = {
	.owner = THIS_MODULE,
	.write = run_write,
};

static int result_show(struct seq_file *m, void *unused)
{
	unsigned long total = 0;
	int cpu;

	mutex_lock(&run_lock);
	for_each_online_cpu(cpu) {
		unsigned long n = read_count(cpu);

		seq_printf(m, "cpu%d %lu\n", cpu, n);
		total += n;
	}
	seq_printf(m, "total %lu\nexpected %lu\n", total, expected);
	mutex_unlock(&run_lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(result);

static int __init pcpulab_init(void)
{
	dir = debugfs_create_dir("pcpulab", NULL);
	debugfs_create_file("run", 0200, dir, NULL, &run_fops);
	debugfs_create_file("result", 0444, dir, NULL, &result_fops);
	return 0;
}

static void __exit pcpulab_exit(void)
{
	debugfs_remove(dir);
}

module_init(pcpulab_init);
module_exit(pcpulab_exit);
MODULE_DESCRIPTION("Lab 19/1: per-CPU counters");
MODULE_LICENSE("GPL");
