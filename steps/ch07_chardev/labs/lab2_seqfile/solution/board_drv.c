// SPDX-License-Identifier: GPL-2.0
/* Lab 07/2: a message board. /dev/board0..3 (cdev), /dev/boardctl (misc). */
#include <linux/cdev.h>
#include <linux/debugfs.h>
#include <linux/device.h>
#include <linux/fs.h>
#include <linux/list.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define BOARD_NR	4	/* minors 0..3 */
#define BOARD_TEXT	64	/* longest message, with the final NUL */
#define BOARD_MAX	1000	/* most messages kept */

struct record {
	struct list_head node;
	unsigned int id;
	unsigned int minor;
	char text[BOARD_TEXT];
};

static LIST_HEAD(records);
static DEFINE_MUTEX(records_lock);	/* records, nr_records, next_id */
static unsigned int nr_records, next_id;

static dev_t board_base;
static struct cdev *board_cdev;
static struct class *board_class;
static struct dentry *board_dir;

static void board_clear(void)
{
	struct record *r, *tmp;

	mutex_lock(&records_lock);
	list_for_each_entry_safe(r, tmp, &records, node) {
		list_del(&r->node);
		kfree(r);
	}
	nr_records = 0;
	mutex_unlock(&records_lock);
}

/* ---- /dev/board0..3 ---- */

static ssize_t board_write(struct file *file, const char __user *buf,
			   size_t count, loff_t *ppos)
{
	struct record *r;

	if (!count)
		return 0;
	if (count >= BOARD_TEXT)
		return -EINVAL;

	r = kzalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return -ENOMEM;
	if (copy_from_user(r->text, buf, count)) {
		kfree(r);
		return -EFAULT;
	}
	if (r->text[count - 1] == '\n')	/* one message is one line */
		r->text[count - 1] = '\0';
	if (strchr(r->text, '\n')) {
		kfree(r);
		return -EINVAL;
	}
	r->minor = iminor(file_inode(file));

	mutex_lock(&records_lock);
	if (nr_records == BOARD_MAX) {
		mutex_unlock(&records_lock);
		kfree(r);
		return -ENOSPC;
	}
	r->id = next_id++;
	nr_records++;
	list_add_tail(&r->node, &records);
	mutex_unlock(&records_lock);
	return count;
}

static const struct file_operations board_fops = {
	.owner	= THIS_MODULE,
	.write	= board_write,
};

/* ---- /dev/boardctl ---- */

static ssize_t ctl_read(struct file *file, char __user *buf, size_t count,
			loff_t *ppos)
{
	char line[32];
	int len;

	mutex_lock(&records_lock);
	len = scnprintf(line, sizeof(line), "count %u\n", nr_records);
	mutex_unlock(&records_lock);
	return simple_read_from_buffer(buf, count, ppos, line, len);
}

static ssize_t ctl_write(struct file *file, const char __user *buf,
			 size_t count, loff_t *ppos)
{
	char cmd[8] = "";

	if (count >= sizeof(cmd))
		return -EINVAL;
	if (copy_from_user(cmd, buf, count))
		return -EFAULT;
	if (!sysfs_streq(cmd, "clear"))
		return -EINVAL;
	board_clear();
	return count;
}

static const struct file_operations ctl_fops = {
	.owner	= THIS_MODULE,
	.read	= ctl_read,
	.write	= ctl_write,
};

static struct miscdevice ctl_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "boardctl",
	.fops	= &ctl_fops,
};

/* ---- /proc/board ---- */

static void *board_seq_start(struct seq_file *m, loff_t *pos)
{
	mutex_lock(&records_lock);
	return seq_list_start(&records, *pos);
}

static void *board_seq_next(struct seq_file *m, void *v, loff_t *pos)
{
	return seq_list_next(v, &records, pos);
}

/* called after every ->start(), even one that returned NULL */
static void board_seq_stop(struct seq_file *m, void *v)
{
	mutex_unlock(&records_lock);
}

static int board_seq_show(struct seq_file *m, void *v)
{
	struct record *r = list_entry(v, struct record, node);

	seq_printf(m, "%u board%u %s\n", r->id, r->minor, r->text);
	return 0;
}

static const struct seq_operations board_seq_ops = {
	.start	= board_seq_start,
	.next	= board_seq_next,
	.stop	= board_seq_stop,
	.show	= board_seq_show,
};

/* ---- debugfs: board/records, the same list with a header line ---- */

static void *records_seq_start(struct seq_file *m, loff_t *pos)
{
	mutex_lock(&records_lock);
	/* position 0 is the header, message n is at position n + 1 */
	return seq_list_start_head(&records, *pos);
}

static int records_seq_show(struct seq_file *m, void *v)
{
	struct record *r;

	if (v == &records) {
		seq_puts(m, "id minor len text\n");
		return 0;
	}
	r = list_entry(v, struct record, node);
	seq_printf(m, "%u %u %zu %s\n", r->id, r->minor, strlen(r->text),
		   r->text);
	return 0;
}

static const struct seq_operations records_sops = {
	.start	= records_seq_start,
	.next	= board_seq_next,
	.stop	= board_seq_stop,
	.show	= records_seq_show,
};
DEFINE_SEQ_ATTRIBUTE(records);

/* ---- load and unload ---- */

static int __init board_init(void)
{
	struct device *dev;
	int ret, i;

	ret = alloc_chrdev_region(&board_base, 0, BOARD_NR, "board");
	if (ret)
		return ret;

	/*
	 * Not a static struct cdev: its release may run after cdev_del() has
	 * returned, when the module's memory is no longer there.
	 */
	board_cdev = cdev_alloc();
	if (!board_cdev) {
		ret = -ENOMEM;
		goto err_region;
	}
	board_cdev->ops = &board_fops;
	board_cdev->owner = THIS_MODULE;
	ret = cdev_add(board_cdev, board_base, BOARD_NR);
	if (ret) {
		kobject_put(&board_cdev->kobj);
		goto err_region;
	}

	board_class = class_create("board");
	if (IS_ERR(board_class)) {
		ret = PTR_ERR(board_class);
		goto err_cdev;
	}

	for (i = 0; i < BOARD_NR; i++) {
		dev = device_create(board_class, NULL, board_base + i, NULL,
				    "board%d", i);
		if (IS_ERR(dev)) {
			ret = PTR_ERR(dev);
			goto err_devices;
		}
	}

	ret = misc_register(&ctl_misc);
	if (ret)
		goto err_devices;

	if (!proc_create_seq("board", 0444, NULL, &board_seq_ops)) {
		ret = -ENOMEM;
		goto err_misc;
	}

	board_dir = debugfs_create_dir("board", NULL);
	debugfs_create_file("records", 0444, board_dir, NULL, &records_fops);
	return 0;

err_misc:
	misc_deregister(&ctl_misc);
err_devices:
	while (i--)
		device_destroy(board_class, board_base + i);
	class_destroy(board_class);
err_cdev:
	cdev_del(board_cdev);
err_region:
	unregister_chrdev_region(board_base, BOARD_NR);
	board_clear();	/* /dev may have been written to already */
	return ret;
}

static void __exit board_exit(void)
{
	int i;

	debugfs_remove_recursive(board_dir);
	remove_proc_entry("board", NULL);
	misc_deregister(&ctl_misc);
	for (i = 0; i < BOARD_NR; i++)
		device_destroy(board_class, board_base + i);
	class_destroy(board_class);
	cdev_del(board_cdev);
	unregister_chrdev_region(board_base, BOARD_NR);
	board_clear();	/* last: nobody can reach the list any more */
}

module_init(board_init);
module_exit(board_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 07/2: cdev, misc and seq_file");
