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

struct rule {
	struct list_head node;
	struct rcu_head rcu;
	u8 proto;
	__be16 dport;		/* 0: any port (icmp) */
	atomic64_t hits;
};

/* readers: the hook, under RCU. Writers: proc writes, under rules_lock. */
static LIST_HEAD(rules);
static DEFINE_MUTEX(rules_lock);

static bool match_rules(u8 proto, __be16 dport)
{
	struct rule *r;

	list_for_each_entry_rcu(r, &rules, node) {
		if (r->proto == proto && (!r->dport || r->dport == dport)) {
			atomic64_inc(&r->hits);
			return true;
		}
	}
	return false;
}

static unsigned int skbfw_hook(void *priv, struct sk_buff *skb,
			       const struct nf_hook_state *state)
{
	const struct iphdr *iph = ip_hdr(skb);	/* linear: ip_rcv() pulled it */
	int off = skb_network_offset(skb) + ip_hdrlen(skb);
	__be16 dport = 0;

	atomic64_inc(&counters[C_SEEN]);
	if (skb_is_nonlinear(skb))
		atomic64_inc(&counters[C_NONLINEAR]);

	switch (iph->protocol) {
	case IPPROTO_TCP:
		atomic64_inc(&counters[C_TCP]);
		break;
	case IPPROTO_UDP:
		atomic64_inc(&counters[C_UDP]);
		break;
	case IPPROTO_ICMP:
		atomic64_inc(&counters[C_ICMP]);
		break;
	default:
		atomic64_inc(&counters[C_OTHER]);
		return NF_ACCEPT;
	}

	/* only the first fragment carries the transport header */
	if (iph->frag_off & htons(IP_OFFSET))
		return NF_ACCEPT;

	if (iph->protocol == IPPROTO_TCP) {
		struct tcphdr buf;
		const struct tcphdr *th;

		th = skb_header_pointer(skb, off, sizeof(buf), &buf);
		if (!th)
			return NF_ACCEPT;
		dport = th->dest;
	} else if (iph->protocol == IPPROTO_UDP) {
		struct udphdr buf;
		const struct udphdr *uh;

		uh = skb_header_pointer(skb, off, sizeof(buf), &buf);
		if (!uh)
			return NF_ACCEPT;
		dport = uh->dest;
	}

	/* netfilter calls us under rcu_read_lock() */
	if (!match_rules(iph->protocol, dport))
		return NF_ACCEPT;

	atomic64_inc(&counters[C_DROPPED]);
	return NF_DROP;		/* the core frees the skb */
}

static const struct nf_hook_ops skbfw_ops = {
	.hook		= skbfw_hook,
	.pf		= NFPROTO_IPV4,
	.hooknum	= NF_INET_PRE_ROUTING,
	.priority	= NF_IP_PRI_FIRST,
};

static void flush_rules(void)
{
	struct rule *r, *tmp;

	list_for_each_entry_safe(r, tmp, &rules, node) {
		list_del_rcu(&r->node);
		kfree_rcu(r, rcu);
	}
}

static int add_rule(u8 proto, u16 port)
{
	struct rule *r = kzalloc(sizeof(*r), GFP_KERNEL);

	if (!r)
		return -ENOMEM;
	r->proto = proto;
	r->dport = htons(port);
	list_add_tail_rcu(&r->node, &rules);
	return 0;
}

static ssize_t skbfw_write(struct file *file, const char __user *ubuf,
			   size_t len, loff_t *pos)
{
	char line[32], name[8];
	unsigned int port = 0;
	int n, err = 0;
	u8 proto;

	if (len >= sizeof(line))
		return -EINVAL;
	if (copy_from_user(line, ubuf, len))
		return -EFAULT;
	line[len] = '\0';

	mutex_lock(&rules_lock);
	if (sysfs_streq(line, "flush")) {
		flush_rules();
		goto out;
	}
	n = sscanf(line, "drop %7s %u", name, &port);
	if (n == 2 && !strcmp(name, "tcp") && port && port <= U16_MAX) {
		proto = IPPROTO_TCP;
	} else if (n == 2 && !strcmp(name, "udp") && port && port <= U16_MAX) {
		proto = IPPROTO_UDP;
	} else if (n == 1 && !strcmp(name, "icmp")) {
		proto = IPPROTO_ICMP;
	} else {
		err = -EINVAL;
		goto out;
	}
	err = add_rule(proto, port);
out:
	mutex_unlock(&rules_lock);
	return err ? err : len;
}

static int skbfw_show(struct seq_file *m, void *v)
{
	struct rule *r;
	int i;

	for (i = 0; i < C_NR; i++)
		seq_printf(m, "%s %lld\n", counter_names[i],
			   atomic64_read(&counters[i]));

	mutex_lock(&rules_lock);
	list_for_each_entry(r, &rules, node)
		seq_printf(m, "rule %s %u hits %lld\n",
			   r->proto == IPPROTO_TCP ? "tcp" :
			   r->proto == IPPROTO_UDP ? "udp" : "icmp",
			   ntohs(r->dport), atomic64_read(&r->hits));
	mutex_unlock(&rules_lock);
	return 0;
}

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
	struct proc_dir_entry *pde;
	int err;

	pde = proc_create("skbfw", 0644, NULL, &skbfw_proc_ops);
	if (!pde)
		return -ENOMEM;
	err = nf_register_net_hook(&init_net, &skbfw_ops);
	if (err)
		proc_remove(pde);
	return err;
}

static void __exit skbfw_exit(void)
{
	remove_proc_entry("skbfw", NULL);	/* no more writers */
	nf_unregister_net_hook(&init_net, &skbfw_ops);
	synchronize_net();	/* wait for hooks still running */
	flush_rules();
}

module_init(skbfw_init);
module_exit(skbfw_exit);
MODULE_DESCRIPTION("Count and drop IPv4 packets (lab 28/1)");
MODULE_LICENSE("GPL");
