// SPDX-License-Identifier: GPL-2.0
/*
 * hotlog: /dev/hotlog takes log records. Every write() is one record; the
 * driver adds its CRC32 to a running sum. read() returns "<records> <sum>\n".
 *
 * It gives the right answers, but it is much slower than it has to be.
 * TODO(4): find out why with perf, then fix it here.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/uaccess.h>

#define REC_MAX 256

static DEFINE_MUTEX(hot_lock);	/* protects the two totals */
static u32 crc_table[256];
static u64 nr_records;
static u32 crc_sum;

static void __init crc_build_table(void)
{
	u32 c;
	int i, k;

	for (i = 0; i < 256; i++) {
		c = i;
		for (k = 0; k < 8; k++)
			c = c & 1 ? 0xedb88320 ^ (c >> 1) : c >> 1;
		crc_table[i] = c;
	}
}

/* noinline: keeps its own name in a profile */
static noinline u32 record_checksum(const u8 *p, size_t len)
{
	u32 c = ~0;

	while (len--)
		c = crc_table[(c ^ *p++) & 0xff] ^ (c >> 8);
	return ~c;
}

/* the record as hex digits, for the debug message */
static noinline void record_describe(const u8 *p, size_t len, char *out,
				     size_t size)
{
	size_t i;
	int n = 0;

	for (i = 0; i < len; i++)
		n += scnprintf(out + n, size - n, "%02x ", p[i]);
}

static ssize_t hot_write(struct file *file, const char __user *buf,
			 size_t len, loff_t *ppos)
{
	char text[REC_MAX * 3 + 1];
	u8 rec[REC_MAX];

	if (!len || len > REC_MAX)
		return -EINVAL;
	if (copy_from_user(rec, buf, len))
		return -EFAULT;

	record_describe(rec, len, text, sizeof(text));
	pr_debug("record: %s\n", text);

	mutex_lock(&hot_lock);
	crc_sum += record_checksum(rec, len);
	nr_records++;
	mutex_unlock(&hot_lock);
	return len;
}

static ssize_t hot_read(struct file *file, char __user *buf, size_t len,
			loff_t *ppos)
{
	char line[48];
	int n;

	mutex_lock(&hot_lock);
	n = scnprintf(line, sizeof(line), "%llu %u\n", nr_records, crc_sum);
	mutex_unlock(&hot_lock);
	return simple_read_from_buffer(buf, len, ppos, line, n);
}

static const struct file_operations hot_fops = {
	.owner = THIS_MODULE,
	.write = hot_write,
	.read = hot_read,
};

static struct miscdevice hot_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "hotlog",
	.fops = &hot_fops,
};

static int __init hot_init(void)
{
	/* before anyone can open the device; afterwards it is only read */
	crc_build_table();
	return misc_register(&hot_dev);
}

static void __exit hot_exit(void)
{
	misc_deregister(&hot_dev);
}

module_init(hot_init);
module_exit(hot_exit);
MODULE_DESCRIPTION("chapter 25 lab: a driver with a hot spot");
MODULE_LICENSE("GPL");
