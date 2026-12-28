// SPDX-License-Identifier: GPL-2.0
/* One kthread per CPU, each adds 1 to three kinds of counter. */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/completion.h>
#include <linux/spinlock.h>
#include <linux/ktime.h>

static int loops = 1000000;
module_param(loops, int, 0444);

static int plain;
static atomic_t atom = ATOMIC_INIT(0);
static int locked;
static DEFINE_SPINLOCK(lock);

enum mode { PLAIN, ATOMIC, SPIN };
static enum mode mode;
static atomic_t ready, running;
static int nthreads;
static DECLARE_COMPLETION(done);

/* not inlined, so that objdump can show it by name */
static noinline void add_atomic(void)
{
	atomic_inc(&atom);
}

static int worker(void *unused)
{
	int i;

	atomic_inc(&ready);
	while (atomic_read(&ready) < nthreads)	/* start together */
		cpu_relax();

	for (i = 0; i < loops; i++) {
		switch (mode) {
		case PLAIN:
			/* what plain++ does; keeps gcc from merging loops */
			WRITE_ONCE(plain, READ_ONCE(plain) + 1);
			break;
		case ATOMIC:
			add_atomic();
			break;
		case SPIN:
			spin_lock(&lock);
			locked++;
			spin_unlock(&lock);
			break;
		}
		if (!(i % 4096))
			cond_resched();
	}
	if (atomic_dec_and_test(&running))
		complete(&done);
	return 0;
}

static void run(enum mode m, const char *name)
{
	struct task_struct *t;
	int cpu, got;
	u64 t0, ns;

	mode = m;
	nthreads = num_online_cpus();
	atomic_set(&ready, 0);
	atomic_set(&running, nthreads);
	reinit_completion(&done);
	t0 = ktime_get_ns();
	for_each_online_cpu(cpu) {
		t = kthread_create(worker, NULL, "count/%d", cpu);
		if (IS_ERR(t)) {
			/* too few threads: let the others start and finish */
			atomic_inc(&ready);
			if (atomic_dec_and_test(&running))
				complete(&done);
			continue;
		}
		kthread_bind(t, cpu);
		wake_up_process(t);
	}
	wait_for_completion(&done);
	ns = ktime_get_ns() - t0;

	got = m == PLAIN ? plain : m == ATOMIC ? atomic_read(&atom) : locked;
	pr_info("%-8s expected %d  got %d  lost %d  %llu ms\n", name,
		nthreads * loops, got, nthreads * loops - got,
		div_u64(ns, NSEC_PER_MSEC));
}

static int __init count_init(void)
{
	pr_info("%u CPUs, %d increments each\n", num_online_cpus(), loops);
	run(PLAIN, "plain");
	run(ATOMIC, "atomic_t");
	run(SPIN, "spinlock");
	return 0;
}

static void __exit count_exit(void)
{
}

module_init(count_init);
module_exit(count_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("lost updates with and without protection");
