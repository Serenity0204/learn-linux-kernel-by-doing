// SPDX-License-Identifier: GPL-2.0
/*
 * The program under observation. Writing "N" to /proc/victim runs N rounds in
 * the context of the writer. One round:
 *   4 x kmalloc(100), size not known to the compiler, 3 of them freed
 *   2 x kmalloc(256), size a constant, 1 of them freed
 * Writing "release" frees what was leaked. No need to edit this file.
 */
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/string.h>
#include <linux/uaccess.h>

#define MAX_LEAKS 4096

static unsigned int var_size = 100;
module_param(var_size, uint, 0444);

static void *leaks[MAX_LEAKS];
static unsigned int nr_leaks;
static DEFINE_SPINLOCK(leak_lock);

static void leak(void *p)
{
	spin_lock(&leak_lock);
	if (nr_leaks < MAX_LEAKS) {
		leaks[nr_leaks++] = p;
		p = NULL;
	}
	spin_unlock(&leak_lock);
	kfree(p);
}

static void release(void)
{
	void *p;

	do {
		spin_lock(&leak_lock);
		p = nr_leaks ? leaks[--nr_leaks] : NULL;
		spin_unlock(&leak_lock);
		kfree(p);
	} while (p);
}

static noinline void one_round(void)
{
	void *v[4], *c[2];
	int i;

	for (i = 0; i < 4; i++)
		v[i] = kmalloc(var_size, GFP_KERNEL);
	for (i = 0; i < 2; i++)
		c[i] = kmalloc(256, GFP_KERNEL);
	for (i = 0; i < 3; i++)
		kfree(v[i]);
	kfree(c[0]);
	leak(v[3]);
	leak(c[1]);
}

static ssize_t victim_write(struct file *file, const char __user *ubuf,
			    size_t count, loff_t *ppos)
{
	char buf[16] = "";
	unsigned int n;

	if (count >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;
	if (sysfs_streq(buf, "release")) {
		release();
		return count;
	}
	if (kstrtouint(buf, 0, &n))
		return -EINVAL;
	while (n--)
		one_round();
	return count;
}

static const struct proc_ops victim_ops = {
	.proc_write	= victim_write,
};

static int __init victim_init(void)
{
	return proc_create("victim", 0200, NULL, &victim_ops) ? 0 : -ENOMEM;
}

static void __exit victim_exit(void)
{
	remove_proc_entry("victim", NULL);
	release();
}

module_init(victim_init);
module_exit(victim_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 24/2: a module that leaks a known amount");
