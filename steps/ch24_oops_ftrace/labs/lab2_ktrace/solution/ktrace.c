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

#define CREATE_TRACE_POINTS
#include "ktrace_trace.h"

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

static int maxactive;
module_param(maxactive, int, 0444);

/*
 * Probe handlers cannot sleep and must not allocate: everything is static,
 * and a raw spinlock with interrupts off protects it.
 */
static DEFINE_RAW_SPINLOCK(lock);
static struct proc_stats procs[MAX_PROCS];
static struct record records[MAX_RECORDS];
static DEFINE_HASHTABLE(live_objects, 10);
static unsigned long dropped;	/* allocations lost: table full */

static struct proc_stats *find_proc(pid_t pid)
{
	int i;

	for (i = 0; i < MAX_PROCS; i++)
		if (procs[i].pid == pid)
			return &procs[i];
	return NULL;
}

static struct record *find_record(const void *ptr)
{
	struct record *r;

	hash_for_each_possible(live_objects, r, node, (unsigned long)ptr)
		if (r->ptr == ptr)
			return r;
	return NULL;
}

static void forget(struct record *r)
{
	hash_del(&r->node);
	r->ptr = NULL;
}

static void account_free(const void *ptr)
{
	struct record *r = find_record(ptr);

	if (!r)
		return;
	r->owner->frees++;
	r->owner->live--;
	r->owner->live_bytes -= r->size;
	forget(r);
}

static void account_alloc(struct proc_stats *p, const void *ptr,
			  size_t size, unsigned long caller)
{
	static unsigned int next;
	struct record *r;
	unsigned int i;

	p->allocs++;
	p->bytes += size;
	/* the same address again: the free went past kfree() */
	r = find_record(ptr);
	if (r)
		account_free(ptr);
	for (i = 0; i < MAX_RECORDS; i++, next++) {
		r = &records[next % MAX_RECORDS];
		if (r->ptr)
			continue;
		r->ptr = ptr;
		r->size = size;
		r->caller = caller;
		r->owner = p;
		hash_add(live_objects, &r->node, (unsigned long)ptr);
		p->live++;
		p->live_bytes += size;
		return;
	}
	dropped++;
}

/* Returning 1 means: skip the return handler for this call. */
static int remember_call(struct kretprobe_instance *ri, size_t size)
{
	struct call_info *info = (struct call_info *)ri->data;
	struct proc_stats *p;
	unsigned long flags;
	bool wanted;

	if (!in_task())
		return 1;
	raw_spin_lock_irqsave(&lock, flags);
	p = find_proc(task_tgid_nr(current));
	wanted = p && p->active;
	raw_spin_unlock_irqrestore(&lock, flags);
	if (!wanted)
		return 1;
	info->size = size;
	info->pid = task_tgid_nr(current);
	return 0;
}

/* __kmalloc_noprof(size, flags) */
static int kmalloc_entry(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	return remember_call(ri, regs_get_kernel_argument(regs, 0));
}

/* __kmalloc_cache_noprof(cache, flags, size) */
static int cache_entry(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	return remember_call(ri, regs_get_kernel_argument(regs, 2));
}

static int alloc_return(struct kretprobe_instance *ri, struct pt_regs *regs)
{
	struct call_info *info = (struct call_info *)ri->data;
	const void *ptr = (const void *)regs_return_value(regs);
	unsigned long caller = get_kretprobe_retaddr(ri);
	struct proc_stats *p;
	unsigned long flags;

	if (!ptr)
		return 0;
	raw_spin_lock_irqsave(&lock, flags);
	p = find_proc(info->pid);
	if (p)
		account_alloc(p, ptr, info->size, caller);
	raw_spin_unlock_irqrestore(&lock, flags);
	if (p)
		trace_ktrace_alloc(info->pid, ptr, info->size, caller);
	return 0;
}

/* kfree(ptr): any process may free what a watched one allocated. */
static int kfree_pre(struct kprobe *kp, struct pt_regs *regs)
{
	const void *ptr = (const void *)regs_get_kernel_argument(regs, 0);
	unsigned long flags;

	if (!ptr)
		return 0;
	raw_spin_lock_irqsave(&lock, flags);
	account_free(ptr);
	raw_spin_unlock_irqrestore(&lock, flags);
	return 0;
}

static struct kretprobe kmalloc_probe = {
	.kp.symbol_name	= "__kmalloc_noprof",
	.entry_handler	= kmalloc_entry,
	.handler	= alloc_return,
	.data_size	= sizeof(struct call_info),
};

static struct kretprobe cache_probe = {
	.kp.symbol_name	= "__kmalloc_cache_noprof",
	.entry_handler	= cache_entry,
	.handler	= alloc_return,
	.data_size	= sizeof(struct call_info),
};

static struct kprobe kfree_probe = {
	.symbol_name	= "kfree",
	.pre_handler	= kfree_pre,
};

static ssize_t ktrace_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	char buf[32] = "", cmd[8];
	struct proc_stats *p;
	unsigned long flags;
	int pid, i, ret = 0;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	if (sscanf(buf, "%7s %d", cmd, &pid) != 2 || pid <= 0)
		return -EINVAL;

	raw_spin_lock_irqsave(&lock, flags);
	p = find_proc(pid);
	if (!strcmp(cmd, "add")) {
		if (p) {
			ret = -EEXIST;
		} else {
			p = find_proc(0);
			if (p)
				*p = (struct proc_stats){ .pid = pid,
							  .active = true };
			else
				ret = -ENOSPC;
		}
	} else if (!p) {
		ret = -ESRCH;
	} else if (!strcmp(cmd, "stop")) {
		p->active = false;
	} else if (!strcmp(cmd, "del")) {
		for (i = 0; i < MAX_RECORDS; i++)
			if (records[i].ptr && records[i].owner == p)
				forget(&records[i]);
		p->pid = 0;
	} else {
		ret = -EINVAL;
	}
	raw_spin_unlock_irqrestore(&lock, flags);
	return ret ? ret : count;
}

static int ktrace_show(struct seq_file *m, void *v)
{
	unsigned long flags, missed;
	int i;

	raw_spin_lock_irqsave(&lock, flags);
	for (i = 0; i < MAX_PROCS; i++) {
		struct proc_stats *p = &procs[i];

		if (p->pid)
			seq_printf(m, "pid %d allocs %lu bytes %lu frees %lu live %lu live_bytes %lu\n",
				   p->pid, p->allocs, p->bytes, p->frees,
				   p->live, p->live_bytes);
	}
	missed = dropped + kmalloc_probe.nmissed + cache_probe.nmissed +
		 kmalloc_probe.kp.nmissed + cache_probe.kp.nmissed +
		 kfree_probe.nmissed;
	raw_spin_unlock_irqrestore(&lock, flags);
	seq_printf(m, "missed %lu\n", missed);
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

/* The list of leaks: one line per live record, walked with the lock held. */
static unsigned long leaks_flags;

static void *leaks_find(loff_t *pos)
{
	while (*pos < MAX_RECORDS) {
		if (records[*pos].ptr)
			return &records[*pos];
		++*pos;
	}
	return NULL;
}

static void *leaks_start(struct seq_file *m, loff_t *pos)
{
	unsigned long flags;

	raw_spin_lock_irqsave(&lock, flags);
	leaks_flags = flags;
	return leaks_find(pos);
}

static void *leaks_next(struct seq_file *m, void *v, loff_t *pos)
{
	++*pos;
	return leaks_find(pos);
}

static void leaks_stop(struct seq_file *m, void *v)
{
	raw_spin_unlock_irqrestore(&lock, leaks_flags);
}

static int leaks_show(struct seq_file *m, void *v)
{
	struct record *r = v;

	seq_printf(m, "pid %d size %zu from %pS\n", r->owner->pid, r->size,
		   (void *)r->caller);
	return 0;
}

static const struct seq_operations leaks_ops = {
	.start	= leaks_start,
	.next	= leaks_next,
	.stop	= leaks_stop,
	.show	= leaks_show,
};

static int __init ktrace_init(void)
{
	struct kretprobe *rets[] = { &kmalloc_probe, &cache_probe };
	int ret;

	kmalloc_probe.maxactive = maxactive;
	cache_probe.maxactive = maxactive;

	ret = register_kprobe(&kfree_probe);
	if (ret)
		return ret;
	ret = register_kretprobes(rets, ARRAY_SIZE(rets));
	if (ret)
		goto err_kfree;
	ret = -ENOMEM;
	if (!proc_create("ktrace", 0600, NULL, &ktrace_ops))
		goto err_ret;
	if (!proc_create_seq("ktrace_leaks", 0400, NULL, &leaks_ops))
		goto err_proc;
	return 0;

err_proc:
	remove_proc_entry("ktrace", NULL);
err_ret:
	unregister_kretprobes(rets, ARRAY_SIZE(rets));
err_kfree:
	unregister_kprobe(&kfree_probe);
	return ret;
}

static void __exit ktrace_exit(void)
{
	struct kretprobe *rets[] = { &kmalloc_probe, &cache_probe };

	/* waits for readers and writers that are inside our functions */
	remove_proc_entry("ktrace_leaks", NULL);
	remove_proc_entry("ktrace", NULL);
	/* after these return no handler is running or can start */
	unregister_kretprobes(rets, ARRAY_SIZE(rets));
	unregister_kprobe(&kfree_probe);
	tracepoint_synchronize_unregister();
}

module_init(ktrace_init);
module_exit(ktrace_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 24/2: a small allocation tracer");
