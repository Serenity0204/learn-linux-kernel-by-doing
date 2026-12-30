// SPDX-License-Identifier: GPL-2.0
/* skbfw: count IPv4 packets and drop them by rules written to /proc/skbfw. */
#include <linux/module.h>
#include <linux/ip.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/rculist.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/netdevice.h>
#include <net/ip.h>
#include <net/net_namespace.h>

enum { C_SEEN, C_TCP, C_UDP, C_ICMP, C_OTHER, C_NONLINEAR, C_DROPPED, C_NR };

static const char * const counter_names[C_NR] = {
	"seen", "tcp", "udp", "icmp", "other", "nonlinear", "dropped",
};

static atomic64_t counters[C_NR];

/* TODO(3): a rule (protocol, port, hit counter), a list of rules, a lock */

static int skbfw_show(struct seq_file *m, void *v)
{
	int i;

	for (i = 0; i < C_NR; i++)
		seq_printf(m, "%s %lld\n", counter_names[i],
			   atomic64_read(&counters[i]));
	/* TODO(3): one line per rule: "rule udp 9000 hits 3" */
	return 0;
}

static ssize_t skbfw_write(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *pos)
{
	char line[32];

	if (len >= sizeof(line))
		return -EINVAL;
	if (copy_from_user(line, ubuf, len))
		return -EFAULT;
	line[len] = '\0';

	/* TODO(3): "drop tcp PORT", "drop udp PORT", "drop icmp", "flush" */
	return -EINVAL;
}

/* TODO(1): the hook function and its struct nf_hook_ops */
/* TODO(2): find the transport header of every packet, safely */

static int skbfw_open(struct inode *inode, struct file *file)
{
	return single_open(file, skbfw_show, NULL);
}

static const struct proc_ops skbfw_proc_ops = {
	.proc_open	= skbfw_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
	.proc_write	= skbfw_write,
};

static int __init skbfw_init(void)
{
	if (!proc_create("skbfw", 0644, NULL, &skbfw_proc_ops))
		return -ENOMEM;
	/* TODO(1): register the hook in init_net */
	return 0;
}

static void __exit skbfw_exit(void)
{
	remove_proc_entry("skbfw", NULL);
	/* TODO(1): unregister the hook */
	/* TODO(4): nobody may still be looking at a rule when it is freed */
}

module_init(skbfw_init);
module_exit(skbfw_exit);
MODULE_DESCRIPTION("Count and drop IPv4 packets (lab 28/1)");
MODULE_LICENSE("GPL");
