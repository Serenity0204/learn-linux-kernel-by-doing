// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 24/2: who allocated what and never gave it back.
 * echo "add PID" | "stop PID" | "del PID" > /proc/ktrace
 * cat /proc/ktrace          counters per process
 * cat /proc/ktrace_leaks    objects not freed yet
 */
#include <linux/hashtable.h>
#include <linux/kprobes.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/uaccess.h>

/* TODO(5): define CREATE_TRACE_POINTS and include "ktrace_trace.h" */

#define MAX_PROCS	16
#define MAX_RECORDS	8192

struct proc_stats {
	pid_t pid;		/* 0: slot is free */
	bool active;		/* are new allocations counted? */
	unsigned long allocs, bytes, frees, live, live_bytes;
};

struct record {
	struct hlist_node node;
	const void *ptr;	/* NULL: record is free */
	size_t size;
	unsigned long caller;
	struct proc_stats *owner;
};

/* What the entry handler hands to the return handler. */
struct call_info {
	size_t size;
	pid_t pid;
};

static int maxactive;	/* for kretprobe.maxactive, 0 = default */
module_param(maxactive, int, 0444);

/*
 * Probe handlers cannot sleep and must not allocate: everything is static,
 * and a raw spinlock with interrupts off protects it.
 */
static DEFINE_RAW_SPINLOCK(lock);
static struct proc_stats procs[MAX_PROCS];
static struct record records[MAX_RECORDS] __maybe_unused;
static __maybe_unused DEFINE_HASHTABLE(live_objects, 10);
static __maybe_unused unsigned long dropped;	/* allocations lost: table full */

static __maybe_unused struct proc_stats *find_proc(pid_t pid)
{
	int i;

	for (i = 0; i < MAX_PROCS; i++)
		if (procs[i].pid == pid)
			return &procs[i];
	return NULL;
}

/*
 * TODO(2): account one allocation: update p, and remember the object in
 * records[] and live_objects (count it in "dropped" if the table is full).
 * TODO(3): account one free: find the record of ptr, update its owner.
 */

/*
 * TODO(2): entry and return handlers for __kmalloc_noprof() and
 * __kmalloc_cache_noprof(), and the struct kretprobe for each.
 * TODO(3): a struct kprobe on kfree().
 * TODO(5): call trace_ktrace_alloc() for every counted allocation.
 */

static ssize_t ktrace_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	/* TODO(1): parse "add PID", "stop PID", "del PID" and update procs[] */
	return -EINVAL;
}

static int ktrace_show(struct seq_file *m, void *v)
{
	unsigned long flags;
	int i;

	raw_spin_lock_irqsave(&lock, flags);
	for (i = 0; i < MAX_PROCS; i++) {
		struct proc_stats *p = &procs[i];

		if (p->pid)
			seq_printf(m, "pid %d allocs %lu bytes %lu frees %lu live %lu live_bytes %lu\n",
				   p->pid, p->allocs, p->bytes, p->frees,
				   p->live, p->live_bytes);
	}
	raw_spin_unlock_irqrestore(&lock, flags);
	/* TODO(6): print "missed N": everything that was not counted */
	return 0;
}

static int ktrace_open(struct inode *inode, struct file *file)
{
	return single_open(file, ktrace_show, NULL);
}

static const struct proc_ops ktrace_ops = {
	.proc_open	= ktrace_open,
	.proc_read	= seq_read,
	.proc_write	= ktrace_write,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

/*
 * TODO(4): /proc/ktrace_leaks, a seq_file with start/next/stop/show over the
 * live records: "pid %d size %zu from %pS"
 */

static int __init ktrace_init(void)
{
	/* TODO(2), TODO(3): register the probes. TODO(4): the second file. */
	if (!proc_create("ktrace", 0600, NULL, &ktrace_ops))
		return -ENOMEM;
	return 0;
}

static void __exit ktrace_exit(void)
{
	remove_proc_entry("ktrace", NULL);
	/* TODO(6): undo everything else, in an order that is safe under load */
}

module_init(ktrace_init);
module_exit(ktrace_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 24/2: a small allocation tracer");
