// SPDX-License-Identifier: GPL-2.0
/* MYTP: datagrams with ports and a checksum, directly on top of IPv4. */
#include <linux/module.h>
#include <linux/hashtable.h>
#include <linux/ip.h>
#include <net/protocol.h>
#include <net/inet_common.h>
#include <net/udp.h>
#include <net/ip.h>
#include <net/route.h>
#include "mytp.h"

struct mytp_sock {
	struct inet_sock inet;		/* must be first */
	struct hlist_node node;		/* in mytp_ports while it has a port */
};

/* the bound sockets, hashed by port number; used by processes and by softirq */
static DEFINE_HASHTABLE(mytp_ports, 6);
static DEFINE_SPINLOCK(mytp_lock);

static struct mytp_sock *mytp_sk(const struct sock *sk)
{
	return container_of(inet_sk(sk), struct mytp_sock, inet);
}

/* would a datagram for (port, addr) be ambiguous? called with mytp_lock held */
static bool mytp_port_taken(struct net *net, u16 port, __be32 addr)
{
	struct mytp_sock *m;

	hash_for_each_possible(mytp_ports, m, node, port) {
		struct sock *sk = &m->inet.sk;
		__be32 other = m->inet.inet_rcv_saddr;

		if (m->inet.inet_num == port && net_eq(sock_net(sk), net) &&
		    (!addr || !other || addr == other))
			return true;
	}
	return false;
}

/* give sk the port snum, or any free one if snum is 0 */
static int mytp_get_port(struct sock *sk, unsigned short snum)
{
	struct inet_sock *inet = inet_sk(sk);
	__be32 addr = inet->inet_rcv_saddr;
	int err = -EADDRINUSE;
	static u16 rover;
	u16 port = snum;
	int i;

	spin_lock_bh(&mytp_lock);
	if (!snum) {
		for (i = 0; i < 28232; i++) {
			port = 32768 + rover++ % 28232;
			if (!mytp_port_taken(sock_net(sk), port, addr))
				break;
		}
		if (i == 28232)
			goto out;
	} else if (mytp_port_taken(sock_net(sk), port, addr)) {
		goto out;
	}
	inet->inet_num = port;
	hash_add(mytp_ports, &mytp_sk(sk)->node, port);
	err = 0;
out:
	spin_unlock_bh(&mytp_lock);
	return err;
}

static void mytp_unhash(struct sock *sk)
{
	spin_lock_bh(&mytp_lock);
	if (hash_hashed(&mytp_sk(sk)->node))
		hash_del(&mytp_sk(sk)->node);
	inet_sk(sk)->inet_num = 0;
	spin_unlock_bh(&mytp_lock);
}

static int mytp_hash(struct sock *sk)
{
	return 0;	/* only for raw sockets; get_port() does it for us */
}

static int mytp_bind(struct sock *sk, struct sockaddr *uaddr, int addr_len)
{
	struct sockaddr_in *sin = (struct sockaddr_in *)uaddr;
	struct inet_sock *inet = inet_sk(sk);
	__be32 addr;
	int err;

	if (addr_len < sizeof(*sin))
		return -EINVAL;
	if (sin->sin_family != AF_INET)
		return -EAFNOSUPPORT;
	addr = sin->sin_addr.s_addr;
	if (addr && inet_addr_type(sock_net(sk), addr) != RTN_LOCAL)
		return -EADDRNOTAVAIL;

	lock_sock(sk);
	err = -EINVAL;
	if (inet->inet_num)
		goto out;	/* it has a port already */
	inet->inet_rcv_saddr = addr;
	inet->inet_saddr = addr;
	err = mytp_get_port(sk, ntohs(sin->sin_port));
	if (err) {
		inet->inet_rcv_saddr = 0;
		inet->inet_saddr = 0;
		goto out;
	}
	inet->inet_sport = htons(inet->inet_num);
out:
	release_sock(sk);
	return err;
}

static int mytp_connect(struct sock *sk, struct sockaddr *uaddr, int addr_len)
{
	struct sockaddr_in *sin = (struct sockaddr_in *)uaddr;
	struct inet_sock *inet = inet_sk(sk);
	struct flowi4 fl4;
	struct rtable *rt;

	if (addr_len < sizeof(*sin))
		return -EINVAL;
	if (sin->sin_family != AF_INET)
		return -EAFNOSUPPORT;

	lock_sock(sk);
	/* nothing is sent: only remember the peer, and fail early if there is no way */
	rt = ip_route_output_ports(sock_net(sk), &fl4, sk, sin->sin_addr.s_addr,
				   inet->inet_saddr, sin->sin_port,
				   inet->inet_sport, IPPROTO_MYTP, 0,
				   sk->sk_bound_dev_if);
	if (IS_ERR(rt)) {
		release_sock(sk);
		return PTR_ERR(rt);
	}
	ip_rt_put(rt);
	inet->inet_daddr = sin->sin_addr.s_addr;
	inet->inet_dport = sin->sin_port;
	sk->sk_state = TCP_ESTABLISHED;
	release_sock(sk);
	return 0;
}

static int mytp_disconnect(struct sock *sk, int flags)
{
	struct inet_sock *inet = inet_sk(sk);

	lock_sock(sk);
	sk->sk_state = TCP_CLOSE;
	inet->inet_daddr = 0;
	inet->inet_dport = 0;
	release_sock(sk);
	return 0;
}

static int mytp_sendmsg(struct sock *sk, struct msghdr *msg, size_t len)
{
	DECLARE_SOCKADDR(struct sockaddr_in *, sin, msg->msg_name);
	struct inet_sock *inet = inet_sk(sk);
	struct mytp_hdr *mh;
	struct sk_buff *skb;
	struct flowi4 fl4;
	struct rtable *rt;
	__be32 daddr;
	__be16 dport;
	int ulen, err;

	if (msg->msg_flags & ~(MSG_DONTWAIT | MSG_NOSIGNAL))
		return -EOPNOTSUPP;
	if (sin) {
		if (msg->msg_namelen < sizeof(*sin))
			return -EINVAL;
		if (sin->sin_family != AF_INET)
			return -EAFNOSUPPORT;
		daddr = sin->sin_addr.s_addr;
		dport = sin->sin_port;
	} else {
		if (sk->sk_state != TCP_ESTABLISHED)
			return -EDESTADDRREQ;
		daddr = inet->inet_daddr;
		dport = inet->inet_dport;
	}
	if (!dport)
		return -EINVAL;
	/* the length field has 16 bits, and IP adds its header */
	if (len > 0xffff - sizeof(struct iphdr) - sizeof(*mh))
		return -EMSGSIZE;

	/* inet_sendmsg() has called get_port() for us if there was no port */
	rt = ip_route_output_ports(sock_net(sk), &fl4, sk, daddr, inet->inet_saddr,
				   dport, inet->inet_sport, IPPROTO_MYTP, 0,
				   sk->sk_bound_dev_if);
	if (IS_ERR(rt))
		return PTR_ERR(rt);

	/* no fragmentation: one datagram, one packet */
	ulen = sizeof(*mh) + len;
	err = -EMSGSIZE;
	if (ulen + sizeof(struct iphdr) > dst_mtu(&rt->dst))
		goto put_rt;

	/* may sleep until the send buffer has room */
	skb = sock_alloc_send_skb(sk, LL_MAX_HEADER + sizeof(struct iphdr) + ulen,
				  msg->msg_flags & MSG_DONTWAIT, &err);
	if (!skb)
		goto put_rt;
	/* headroom for the headers that the lower layers push in front */
	skb_reserve(skb, LL_MAX_HEADER + sizeof(struct iphdr));
	skb_reset_transport_header(skb);
	mh = skb_put(skb, sizeof(*mh));
	err = memcpy_from_msg(skb_put(skb, len), msg, len);
	if (err) {
		kfree_skb(skb);
		goto put_rt;
	}
	mh->source = inet->inet_sport;
	mh->dest = dport;
	mh->len = htons(ulen);
	mh->check = 0;
	mh->check = csum_tcpudp_magic(fl4.saddr, fl4.daddr, ulen, IPPROTO_MYTP,
				      csum_partial(mh, ulen, 0));

	skb_dst_set(skb, &rt->dst);	/* the skb takes our route reference */
	err = ip_queue_xmit(sk, skb, flowi4_to_flowi(&fl4));
	if (err > 0)
		err = net_xmit_errno(err);
	return err ? err : len;

put_rt:
	ip_rt_put(rt);
	return err;
}

/* find the socket for a datagram, and take a reference on it */
static struct sock *mytp_lookup(struct net *net, __be32 saddr, __be16 sport,
				__be32 daddr, u16 dport)
{
	struct sock *found = NULL;
	struct mytp_sock *m;

	spin_lock(&mytp_lock);	/* we are in softirq context */
	hash_for_each_possible(mytp_ports, m, node, dport) {
		struct sock *sk = &m->inet.sk;
		struct inet_sock *inet = &m->inet;

		if (inet->inet_num != dport || !net_eq(sock_net(sk), net))
			continue;
		if (inet->inet_rcv_saddr && inet->inet_rcv_saddr != daddr)
			continue;
		/* a connected socket hears only its peer */
		if (sk->sk_state == TCP_ESTABLISHED &&
		    (inet->inet_daddr != saddr || inet->inet_dport != sport))
			continue;
		sock_hold(sk);
		found = sk;
		break;
	}
	spin_unlock(&mytp_lock);
	return found;
}

/* called by IP, in softirq context; skb->data points at our header */
static int mytp_rcv(struct sk_buff *skb)
{
	enum skb_drop_reason reason;
	const struct mytp_hdr *mh;
	const struct iphdr *iph;
	struct sock *sk;
	unsigned int ulen;

	reason = SKB_DROP_REASON_PKT_TOO_SMALL;
	if (!pskb_may_pull(skb, sizeof(*mh)))
		goto drop;
	mh = (const struct mytp_hdr *)skb->data;
	ulen = ntohs(mh->len);
	if (ulen < sizeof(*mh) || ulen > skb->len)
		goto drop;
	if (pskb_trim(skb, ulen))
		goto drop;

	/* both calls above may have moved the data: look up the pointers again */
	mh = (const struct mytp_hdr *)skb->data;
	iph = ip_hdr(skb);
	reason = SKB_DROP_REASON_UDP_CSUM;
	if (csum_tcpudp_magic(iph->saddr, iph->daddr, ulen, IPPROTO_MYTP,
			      skb_checksum(skb, 0, ulen, 0)))
		goto drop;

	reason = SKB_DROP_REASON_NO_SOCKET;
	sk = mytp_lookup(dev_net_rcu(skb->dev), iph->saddr, mh->source,
			 iph->daddr, ntohs(mh->dest));
	if (!sk)
		goto drop;

	skb_dst_drop(skb);
	/* queues the skb and wakes the readers, or says why not */
	reason = sock_queue_rcv_skb_reason(sk, skb);
	if (reason)
		sk_skb_reason_drop(sk, skb, reason);
	sock_put(sk);
	return 0;

drop:
	kfree_skb_reason(skb, reason);
	return 0;
}

static int mytp_recvmsg(struct sock *sk, struct msghdr *msg, size_t len, int flags)
{
	DECLARE_SOCKADDR(struct sockaddr_in *, sin, msg->msg_name);
	int copied, full, err;
	struct sk_buff *skb;

	/* sleeps; handles O_NONBLOCK, MSG_DONTWAIT, MSG_PEEK, timeouts, signals */
	skb = skb_recv_datagram(sk, flags, &err);
	if (!skb)
		return err;

	full = skb->len - sizeof(struct mytp_hdr);
	copied = full;
	if (copied > len) {
		copied = len;
		msg->msg_flags |= MSG_TRUNC;
	}
	err = skb_copy_datagram_msg(skb, sizeof(struct mytp_hdr), msg, copied);
	if (!err && sin) {
		sin->sin_family = AF_INET;
		sin->sin_port = ((struct mytp_hdr *)skb->data)->source;
		sin->sin_addr.s_addr = ip_hdr(skb)->saddr;
		memset(sin->sin_zero, 0, sizeof(sin->sin_zero));
		msg->msg_namelen = sizeof(*sin);
	}
	skb_free_datagram(sk, skb);
	if (err)
		return err;
	return (flags & MSG_TRUNC) ? full : copied;
}

static void mytp_close(struct sock *sk, long timeout)
{
	sk_common_release(sk);	/* unhash, orphan, drop the reference */
}

static struct proto mytp_prot = {
	.name		= "MYTP",
	.owner		= THIS_MODULE,
	.obj_size	= sizeof(struct mytp_sock),
	.close		= mytp_close,
	.bind		= mytp_bind,
	.connect	= mytp_connect,
	.disconnect	= mytp_disconnect,
	.sendmsg	= mytp_sendmsg,
	.recvmsg	= mytp_recvmsg,
	.get_port	= mytp_get_port,
	.hash		= mytp_hash,
	.unhash		= mytp_unhash,
};

/* what the socket layer calls; inet_*() pass most of it on to mytp_prot */
static const struct proto_ops mytp_ops = {
	.family		= PF_INET,
	.owner		= THIS_MODULE,
	.release	= inet_release,
	.bind		= inet_bind,
	.connect	= inet_dgram_connect,
	.socketpair	= sock_no_socketpair,
	.accept		= sock_no_accept,
	.getname	= inet_getname,
	.poll		= datagram_poll,
	.ioctl		= inet_ioctl,
	.gettstamp	= sock_gettstamp,
	.listen		= sock_no_listen,
	.shutdown	= sock_no_shutdown,
	.sendmsg	= inet_sendmsg,
	.recvmsg	= inet_recvmsg,
	.mmap		= sock_no_mmap,
};

static struct inet_protosw mytp_protosw = {
	.type		= SOCK_DGRAM,
	.protocol	= IPPROTO_MYTP,
	.prot		= &mytp_prot,
	.ops		= &mytp_ops,
};

static const struct net_protocol mytp_protocol = {
	.handler	= mytp_rcv,
	.no_policy	= 1,
};

static int __init mytp_init(void)
{
	int err;

	err = proto_register(&mytp_prot, 1);	/* 1: make a slab cache */
	if (err)
		return err;
	err = inet_add_protocol(&mytp_protocol, IPPROTO_MYTP);
	if (err) {
		proto_unregister(&mytp_prot);
		return err;
	}
	inet_register_protosw(&mytp_protosw);	/* now socket() works */
	return 0;
}

static void __exit mytp_exit(void)
{
	/* every socket holds a module reference, so none is left */
	inet_unregister_protosw(&mytp_protosw);
	inet_del_protocol(&mytp_protocol, IPPROTO_MYTP);	/* waits for mytp_rcv() */
	proto_unregister(&mytp_prot);
}

module_init(mytp_init);
module_exit(mytp_exit);
MODULE_DESCRIPTION("A small transport protocol on IPv4 (lab 28/3)");
MODULE_LICENSE("GPL");
