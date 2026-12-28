// SPDX-License-Identifier: GPL-2.0
/*
 * One misc device that shows the same driver through four interfaces:
 *   /dev/hello                        data stream
 *   /proc/hello                       human readable status
 *   /sys/class/misc/hello/times       one setting, one value
 *   /sys/kernel/debug/hello/reads     debugging counter
 */
#include <linux/debugfs.h>
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/sysfs.h>
#include <linux/uaccess.h>

#define GREETING	"hello from the kernel\n"
#define GREETING_LEN	(sizeof(GREETING) - 1)
#define MAX_TIMES	4

static unsigned int times = 1;	/* how often /dev/hello repeats the greeting */
static u32 reads;		/* read() calls; a debug counter, not atomic */
static struct dentry *debug_dir;

/* ---- /dev/hello ---- */

static ssize_t hello_read(struct file *file, char __user *buf,
			  size_t count, loff_t *ppos)
{
	char text[MAX_TIMES * GREETING_LEN];
	unsigned int i, n = READ_ONCE(times);
	size_t len = n * GREETING_LEN;

	reads++;
	for (i = 0; i < n; i++)
		memcpy(text + i * GREETING_LEN, GREETING, GREETING_LEN);

	if (*ppos >= len)
		return 0;			/* end of file */
	count = min_t(size_t, count, len - *ppos);
	if (copy_to_user(buf, text + *ppos, count))
		return -EFAULT;
	*ppos += count;
	return count;
}

static const struct file_operations hello_fops = {
	.owner	= THIS_MODULE,
	.read	= hello_read,
};

/* ---- /sys/class/misc/hello/times ---- */

static ssize_t times_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	return sysfs_emit(buf, "%u\n", READ_ONCE(times));
}

static ssize_t times_store(struct device *dev, struct device_attribute *attr,
			   const char *buf, size_t count)
{
	unsigned int val;
	int ret;

	ret = kstrtouint(buf, 0, &val);
	if (ret)
		return ret;
	if (val < 1 || val > MAX_TIMES)
		return -EINVAL;
	WRITE_ONCE(times, val);
	return count;
}
static DEVICE_ATTR_RW(times);

static struct attribute *hello_attrs[] = {
	&dev_attr_times.attr,
	NULL
};
ATTRIBUTE_GROUPS(hello);

static struct miscdevice hello_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "hello",
	.fops	= &hello_fops,
	.groups	= hello_groups,
};

/* ---- /proc/hello ---- */

static int hello_proc_show(struct seq_file *m, void *v)
{
	seq_printf(m, "minor: %d\n", hello_misc.minor);
	seq_printf(m, "times: %u\n", READ_ONCE(times));
	seq_printf(m, "reads: %u\n", reads);
	return 0;
}

static int hello_proc_open(struct inode *inode, struct file *file)
{
	return single_open(file, hello_proc_show, NULL);
}

static const struct proc_ops hello_proc_ops = {
	.proc_open	= hello_proc_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

/* ---- load and unload ---- */

static int __init hello_init(void)
{
	int ret;

	ret = misc_register(&hello_misc);
	if (ret)
		return ret;

	if (!proc_create("hello", 0444, NULL, &hello_proc_ops)) {
		ret = -ENOMEM;
		goto err_misc;
	}

	/* debugfs results are not checked on purpose */
	debug_dir = debugfs_create_dir("hello", NULL);
	debugfs_create_u32("reads", 0444, debug_dir, &reads);
	return 0;

err_misc:
	misc_deregister(&hello_misc);
	return ret;
}

static void __exit hello_exit(void)
{
	debugfs_remove_recursive(debug_dir);
	remove_proc_entry("hello", NULL);
	misc_deregister(&hello_misc);
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("One device, four interfaces");
