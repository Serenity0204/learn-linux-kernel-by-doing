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
static __maybe_unused DEFINE_HASHTABLE(mytp_ports, 6);
static __maybe_unused DEFINE_SPINLOCK(mytp_lock);

static __maybe_unused struct mytp_sock *mytp_sk(const struct sock *sk)
{
	return container_of(inet_sk(sk), struct mytp_sock, inet);
}

/* TODO(1): is (port, addr) already in use in this network namespace? */

/* give sk the port snum, or any free one if snum is 0 */
static int mytp_get_port(struct sock *sk, unsigned short snum)
{
	/*
	 * TODO(1): give sk the port snum (0: choose a free one): set
	 * inet_sk(sk)->inet_num and add the socket to mytp_ports.
	 */
	return -EOPNOTSUPP;
}

static void mytp_unhash(struct sock *sk)
{
	/* TODO(1): take the socket out of mytp_ports, if it is in */
}

static int mytp_hash(struct sock *sk)
{
	return 0;	/* only for raw sockets; get_port() does it for us */
}

static int mytp_bind(struct sock *sk, struct sockaddr *uaddr, int addr_len)
{
	/* TODO(1): check the address, set the fields of inet_sk(sk), get the port */
	return -EOPNOTSUPP;
}

static int mytp_connect(struct sock *sk, struct sockaddr *uaddr, int addr_len)
{
	/* TODO(2): remember the peer: inet_daddr, inet_dport, sk_state */
	return -EOPNOTSUPP;
}

static int mytp_disconnect(struct sock *sk, int flags)
{
	/* TODO(4): forget the peer */
	return -EOPNOTSUPP;
}

static int mytp_sendmsg(struct sock *sk, struct msghdr *msg, size_t len)
{
	/* TODO(2): destination, route, skb, MYTP header, ip_queue_xmit() */
	return -EOPNOTSUPP;
}

/*
 * TODO(3): find the socket for a datagram and take a reference on it.
 * TODO(4): a connected socket hears only its peer.
 */

/* called by IP, in softirq context; skb->data points at our header */
static int mytp_rcv(struct sk_buff *skb)
{
	/*
	 * TODO(3): check the header, the length and the checksum, find the
	 * socket, queue the skb on it. Free the skb on every other path.
	 */
	kfree_skb(skb);
	return 0;
}

static int mytp_recvmsg(struct sock *sk, struct msghdr *msg, size_t len, int flags)
{
	/* TODO(3): take a datagram off the queue and copy it to the user */
	return -EOPNOTSUPP;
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
