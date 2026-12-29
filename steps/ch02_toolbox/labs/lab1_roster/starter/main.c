// SPDX-License-Identifier: GPL-2.0
/*
 * Given: the debugfs files in /sys/kernel/debug/roster/, locking and allocation.
 *
 *   echo "add bob 70" > cmd    echo "del bob" > cmd    echo "purge 60" > cmd
 *   cat list                   cat rank
 *   echo bob > find; cat find
 *   cat check1                 (check2, check3: also the hash table, the tree)
 */
#include <linux/debugfs.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "roster.h"

static struct roster roster;
static DEFINE_MUTEX(lock);
static struct dentry *dir;
static char wanted[NAME_LEN];
static int live;	/* records allocated and not yet freed */

struct person *person_alloc(const char *name, unsigned int score)
{
	struct person *p = kzalloc(sizeof(*p), GFP_KERNEL);

	if (!p)
		return NULL;
	strscpy(p->name, name, sizeof(p->name));
	p->score = score;
	live++;
	return p;
}

void person_free(struct person *p)
{
	/* Poison first: a stale pointer then crashes at once, not some day. */
	memset(p, 0x6b, sizeof(*p));
	kfree(p);
	live--;
}

static ssize_t cmd_write(struct file *file, const char __user *ubuf,
			 size_t len, loff_t *ppos)
{
	char buf[48], name[NAME_LEN];
	unsigned int n;
	int ret = -EINVAL;

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';

	mutex_lock(&lock);
	if (sscanf(buf, "add %15s %u", name, &n) == 2)
		ret = roster_add(&roster, name, n);
	else if (sscanf(buf, "del %15s", name) == 1)
		ret = roster_del(&roster, name);
	else if (sscanf(buf, "purge %u", &n) == 1)
		ret = roster_purge(&roster, n);
	mutex_unlock(&lock);
	return ret < 0 ? ret : len;
}

static const struct file_operations cmd_fops = {
	.owner	= THIS_MODULE,
	.write	= cmd_write,
};

static int list_show(struct seq_file *m, void *v)
{
	mutex_lock(&lock);
	roster_show_list(&roster, m);
	mutex_unlock(&lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(list);

static int rank_show(struct seq_file *m, void *v)
{
	mutex_lock(&lock);
	roster_show_rank(&roster, m);
	mutex_unlock(&lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(rank);

static int find_show(struct seq_file *m, void *v)
{
	struct person *p;

	mutex_lock(&lock);
	p = roster_find(&roster, wanted);
	if (p)
		seq_printf(m, "%s %u\n", p->name, p->score);
	else
		seq_printf(m, "%s not found\n", wanted);
	mutex_unlock(&lock);
	return 0;
}

static int find_open(struct inode *inode, struct file *file)
{
	return single_open(file, find_show, NULL);
}

static ssize_t find_write(struct file *file, const char __user *ubuf,
			  size_t len, loff_t *ppos)
{
	char buf[NAME_LEN + 1];

	if (len >= sizeof(buf))
		return -EINVAL;
	if (copy_from_user(buf, ubuf, len))
		return -EFAULT;
	buf[len] = '\0';
	mutex_lock(&lock);
	strscpy(wanted, strim(buf), sizeof(wanted));
	mutex_unlock(&lock);
	return len;
}

static const struct file_operations find_fops = {
	.owner		= THIS_MODULE,
	.open		= find_open,
	.read		= seq_read,
	.write		= find_write,
	.llseek		= seq_lseek,
	.release	= single_release,
};

static int check_show(struct seq_file *m, void *v)
{
	mutex_lock(&lock);
	roster_check(&roster, m, (long)m->private, live);
	mutex_unlock(&lock);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(check);

static int __init roster_module_init(void)
{
	roster_init(&roster);
	dir = debugfs_create_dir("roster", NULL);
	debugfs_create_file("cmd", 0200, dir, NULL, &cmd_fops);
	debugfs_create_file("list", 0400, dir, NULL, &list_fops);
	debugfs_create_file("rank", 0400, dir, NULL, &rank_fops);
	debugfs_create_file("find", 0600, dir, NULL, &find_fops);
	debugfs_create_file("check1", 0400, dir, (void *)1L, &check_fops);
	debugfs_create_file("check2", 0400, dir, (void *)2L, &check_fops);
	debugfs_create_file("check3", 0400, dir, (void *)3L, &check_fops);
	return 0;
}

static void __exit roster_module_exit(void)
{
	debugfs_remove(dir);
	roster_destroy(&roster);
	pr_info("roster: unloaded, %d records not freed\n", live);
}

module_init(roster_module_init);
module_exit(roster_module_exit);
MODULE_DESCRIPTION("one set of records, three indexes");
MODULE_LICENSE("GPL");
