// SPDX-License-Identifier: GPL-2.0
/*
 * Test program (nothing to change).
 * mytptool ports                       rules of bind()
 * mytptool raw PORT                    receive one datagram on a raw IP socket and check it
 * mytptool send IP PORT TEXT [SPORT]   one datagram
 * mytptool server PORT                 echo every datagram back; stop after 3 quiet seconds
 * mytptool client IP PORT N            N round trips with different sizes
 * mytptool api                         errors, truncation, peek, nonblocking, wakeups (on lo)
 * mytptool count PORT                  count datagrams, print each text
 * mytptool bad IP PORT                 broken datagrams, then one good one
 * mytptool frame IF MAC SRC DST PORT   a good datagram of 6000 bytes, as an Ethernet frame
 * mytptool peers                       a connected socket hears only its peer (on lo)
 * mytptool hold                        keep a socket open until killed
 */
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>
#include "mytp.h"

static unsigned char buf[65536], out[65536];

#define CHECK(cond, ...)					\
	do {							\
		if (!(cond)) {					\
			printf(__VA_ARGS__);			\
			failed(__LINE__);			\
		}						\
	} while (0)

static void failed(int line)
{
	printf(" (mytptool.c line %d, errno: %s)\n", line, strerror(errno));
	exit(1);
}

static struct sockaddr_in addr(const char *ip, int port)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };

	a.sin_addr.s_addr = ip ? inet_addr(ip) : htonl(INADDR_ANY);
	return a;
}

static int mytp(void)
{
	int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_MYTP);

	CHECK(fd >= 0, "socket(AF_INET, SOCK_DGRAM, 253) fails");
	return fd;
}

static int try_bind(int fd, const char *ip, int port)
{
	struct sockaddr_in a = addr(ip, port);

	return bind(fd, (void *)&a, sizeof(a)) ? -errno : 0;
}

static int bound(const char *ip, int port)
{
	int fd = mytp(), err = try_bind(fd, ip, port);

	CHECK(!err, "bind to port %d fails: %d", port, err);
	return fd;
}

static int port_of(int fd)
{
	struct sockaddr_in a = { 0 };
	socklen_t len = sizeof(a);

	CHECK(!getsockname(fd, (void *)&a, &len), "getsockname fails");
	return ntohs(a.sin_port);
}

static void do_ports(void)
{
	int a = bound(NULL, 7000), b = mytp(), c, d, err;

	CHECK(port_of(a) == 7000, "getsockname says %d, not 7000", port_of(a));
	err = try_bind(b, NULL, 7000);
	CHECK(err == -EADDRINUSE, "second bind to 7000: expected EADDRINUSE, got %d", err);
	err = try_bind(b, "127.0.0.1", 7000);
	CHECK(err == -EADDRINUSE, "7000 is bound to any address: 127.0.0.1:7000 got %d", err);
	CHECK(try_bind(a, NULL, 7001) == -EINVAL, "binding one socket twice must give EINVAL");
	CHECK(try_bind(b, "192.0.2.1", 7005) == -EADDRNOTAVAIL,
	      "bind to an address of another machine must give EADDRNOTAVAIL");
	c = bound(NULL, 0);
	d = bound(NULL, 0);
	CHECK(port_of(c) && port_of(d) && port_of(c) != port_of(d),
	      "bind to port 0 gave ports %d and %d", port_of(c), port_of(d));
	close(a);
	err = try_bind(b, "127.0.0.1", 7000);
	CHECK(!err, "after close, the port is still taken: %d", err);
	close(b);
}

/* one's complement sum, as in every internet protocol */
static unsigned short csum(const void *p, int len, unsigned int sum)
{
	const unsigned char *c = p;

	for (; len > 1; len -= 2, c += 2)
		sum += c[0] | c[1] << 8;
	if (len)
		sum += c[0];
	while (sum >> 16)
		sum = (sum & 0xffff) + (sum >> 16);
	return ~sum;
}

static unsigned short mytp_csum(__be32 saddr, __be32 daddr, const void *p, int len)
{
	unsigned int pseudo = (saddr & 0xffff) + (saddr >> 16) + (daddr & 0xffff) +
			      (daddr >> 16) + htons(IPPROTO_MYTP) + htons(len);

	return csum(p, len, pseudo);
}

static void do_raw(int port)
{
	int fd = socket(AF_INET, SOCK_RAW, IPPROTO_MYTP);
	struct pollfd p = { .fd = fd, .events = POLLIN };
	struct iphdr *ip = (void *)buf;
	struct mytp_hdr *mh;
	int n;

	CHECK(fd >= 0, "raw socket");
	printf("ready\n");
	fflush(stdout);
	for (;;) {
		CHECK(poll(&p, 1, 5000) == 1, "no packet of IP protocol 253 arrived");
		n = recv(fd, buf, sizeof(buf), 0);
		mh = (void *)(buf + ip->ihl * 4);
		if (ntohs(mh->dest) == port)
			break;
	}
	n -= ip->ihl * 4;
	CHECK(ntohs(mh->len) == n, "len field %d, but %d bytes came after IP", ntohs(mh->len), n);
	CHECK(mytp_csum(ip->saddr, ip->daddr, mh, n) == 0, "wrong checksum");
	printf("sport=%d text=%.*s\n", ntohs(mh->source), n - 8, (char *)(mh + 1));
}

static void do_send(const char *ip, int port, const char *text, int sport)
{
	struct sockaddr_in a = addr(ip, port);
	int fd = mytp(), n = strlen(text);

	if (sport)
		CHECK(!try_bind(fd, NULL, sport), "bind");
	CHECK(sendto(fd, text, n, 0, (void *)&a, sizeof(a)) == n, "sendto fails");
	CHECK(port_of(fd) != 0, "sending must give the socket a port");
}

static int readable(int fd, int ms)
{
	struct pollfd p = { .fd = fd, .events = POLLIN };

	return poll(&p, 1, ms) == 1;
}

static void do_server(int port)
{
	int fd = bound(NULL, port), n, quiet = 10000;
	struct sockaddr_in from;
	socklen_t len;

	printf("ready\n");
	fflush(stdout);
	while (readable(fd, quiet)) {
		len = sizeof(from);
		n = recvfrom(fd, buf, sizeof(buf), 0, (void *)&from, &len);
		CHECK(n >= 0, "recvfrom");
		CHECK(sendto(fd, buf, n, 0, (void *)&from, len) == n,
		      "sending %d bytes back to port %d fails", n, ntohs(from.sin_port));
		quiet = 3000;
	}
}

static void do_client(const char *ip, int port, int count)
{
	struct sockaddr_in a = addr(ip, port);
	int fd = mytp(), i, j, n, size;

	CHECK(!connect(fd, (void *)&a, sizeof(a)), "connect fails");
	for (i = 0; i < count; i++) {
		size = 1 + (i * 131) % 1400;
		for (j = 0; j < size; j++)
			out[j] = i + j;
		CHECK(send(fd, out, size, 0) == size, "send of %d bytes fails", size);
		CHECK(readable(fd, 5000), "round %d: no answer in 5 s", i);
		n = recv(fd, buf, sizeof(buf), 0);
		CHECK(n == size, "round %d: sent %d bytes, got %d", i, size, n);
		CHECK(!memcmp(buf, out, size), "round %d: the data differ", i);
	}
}

static int rx_fd;
static void *sleeper(void *unused)
{
	static char got[16];

	if (recv(rx_fd, got, sizeof(got), 0) != 4)
		return NULL;
	return got;
}

static void do_api(void)
{
	struct sockaddr_in a = addr("127.0.0.1", 7100), from;
	int rx = bound("127.0.0.1", 7100), tx = mytp(), ep, big = 4096, i, n;
	struct epoll_event ev = { .events = EPOLLIN };
	socklen_t len = sizeof(from);
	pthread_t t;
	void *res;

	CHECK(send(tx, "x", 1, 0) < 0 && errno == EDESTADDRREQ,
	      "send() without connect() must give EDESTADDRREQ");
	CHECK(sendto(tx, buf, 70000, 0, (void *)&a, sizeof(a)) < 0 && errno == EMSGSIZE,
	      "a 70000 byte datagram must give EMSGSIZE");
	CHECK(recv(rx, buf, sizeof(buf), MSG_DONTWAIT) < 0 && errno == EAGAIN,
	      "MSG_DONTWAIT on an empty queue must give EAGAIN");

	CHECK(sendto(tx, "0123456789", 10, 0, (void *)&a, sizeof(a)) == 10, "sendto");
	CHECK(readable(rx, 3000), "a datagram is queued, but poll() does not say so");
	n = recv(rx, buf, 4, MSG_PEEK);
	CHECK(n == 4, "MSG_PEEK into 4 bytes: got %d", n);
	n = recvfrom(rx, buf, 4, MSG_TRUNC, (void *)&from, &len);
	CHECK(n == 10, "MSG_TRUNC must return the full length 10, got %d", n);
	CHECK(!memcmp(buf, "0123", 4), "wrong data");
	CHECK(from.sin_addr.s_addr == a.sin_addr.s_addr && ntohs(from.sin_port) == port_of(tx),
	      "sender address: got port %d, the sender has %d", ntohs(from.sin_port), port_of(tx));
	CHECK(recv(rx, buf, 4, MSG_DONTWAIT) < 0, "the rest of a truncated datagram is gone");

	/* a reader that sleeps must be woken */
	rx_fd = rx;
	pthread_create(&t, NULL, sleeper, NULL);
	usleep(100000);
	sendto(tx, "wake", 4, 0, (void *)&a, sizeof(a));
	alarm(10);
	pthread_join(t, &res);
	alarm(0);
	CHECK(res && !memcmp(res, "wake", 4), "the sleeping recv() got the wrong data");

	ep = epoll_create1(0);
	epoll_ctl(ep, EPOLL_CTL_ADD, rx, &ev);
	CHECK(epoll_wait(ep, &ev, 1, 0) == 0, "epoll says readable, the queue is empty");
	sendto(tx, "ep", 2, 0, (void *)&a, sizeof(a));
	CHECK(epoll_wait(ep, &ev, 1, 3000) == 1, "epoll is not woken by a datagram");
	CHECK(recv(rx, buf, 16, 0) == 2, "recv");

	/* a small receive buffer: the excess is dropped, nothing breaks */
	setsockopt(rx, SOL_SOCKET, SO_RCVBUF, &big, sizeof(big));
	for (i = 0; i < 100; i++)
		CHECK(sendto(tx, buf, 1000, 0, (void *)&a, sizeof(a)) == 1000, "sendto");
	for (i = 0; recv(rx, buf, sizeof(buf), MSG_DONTWAIT) == 1000; i++)
		;
	CHECK(i > 0 && i < 100, "%d of 100 queued in an 8 kB receive buffer", i);
	sendto(tx, buf, 1000, 0, (void *)&a, sizeof(a));	/* left for close() */
}

static void do_count(int port)
{
	int fd = bound(NULL, port), n, count = 0, quiet = 5000;

	printf("ready\n");
	fflush(stdout);
	while (readable(fd, quiet)) {
		n = recv(fd, buf, sizeof(buf), 0);
		CHECK(n >= 0, "recv");
		printf("got %d %.*s\n", n, n > 20 ? 20 : n, buf);
		count++;
		quiet = 1000;
	}
	printf("%d\n", count);
}

/* fills buf with an MYTP datagram, returns its size */
static int build(unsigned char *p, const char *src, const char *dst, int port,
		 const char *text, int textlen)
{
	struct mytp_hdr *mh = (void *)p;
	int n = 8 + textlen;

	memset(p, 0, n);
	memcpy(p + 8, text, strnlen(text, textlen));
	mh->source = htons(999);
	mh->dest = htons(port);
	mh->len = htons(n);
	mh->check = mytp_csum(inet_addr(src), inet_addr(dst), p, n);
	return n;
}

static void send_raw(int fd, const struct sockaddr_in *a, int len)
{
	CHECK(sendto(fd, out, len, 0, (const void *)a, sizeof(*a)) == len,
	      "raw send");
}

static void do_bad(const char *ip, int port)
{
	int fd = socket(AF_INET, SOCK_RAW, IPPROTO_MYTP), n;
	struct sockaddr_in a = addr(ip, 0);
	struct mytp_hdr *mh = (void *)out;
	const char *src = "10.3.0.1";

	n = build(out, src, ip, port, "bad checksum", 12);
	out[9] ^= 0x20;
	send_raw(fd, &a, n);
	n = build(out, src, ip, port, "len too big", 11);
	mh->len = htons(2000);
	send_raw(fd, &a, n);
	n = build(out, src, ip, port, "len too small", 13);
	mh->len = htons(3);
	send_raw(fd, &a, n);
	build(out, src, ip, port, "", 0);
	send_raw(fd, &a, 5);			/* shorter than the header */
	n = build(out, src, ip, port, "nobody there", 12);
	mh->dest = htons(port + 1);
	mh->check = 0;
	mh->check = mytp_csum(inet_addr(src), inet_addr(ip), out, n);
	send_raw(fd, &a, n);
	/* trailing bytes beyond len are not data */
	n = build(out, src, ip, port, "good", 4);
	memset(out + n, 'X', 8);
	send_raw(fd, &a, n + 8);
}

static void do_frame(const char *ifname, const char *mac, const char *src,
		     const char *dst, int port)
{
	static unsigned char frame[8000];
	struct sockaddr_ll to = { .sll_family = AF_PACKET };
	struct iphdr *ip = (void *)(frame + 14);
	int fd = socket(AF_PACKET, SOCK_RAW, htons(ETHERTYPE_IP)), i, n;
	unsigned int m[6];

	n = sscanf(mac, "%x:%x:%x:%x:%x:%x",
		   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
	CHECK(n == 6, "mac");
	for (i = 0; i < 6; i++)
		frame[i] = m[i];
	frame[12] = 0x08;
	n = build(frame + 34, src, dst, port, "paged", 6000);
	ip->version = 4;
	ip->ihl = 5;
	ip->ttl = 64;
	ip->protocol = IPPROTO_MYTP;
	ip->tot_len = htons(20 + n);
	ip->saddr = inet_addr(src);
	ip->daddr = inet_addr(dst);
	ip->check = csum(ip, 20, 0);
	to.sll_ifindex = if_nametoindex(ifname);
	CHECK(sendto(fd, frame, 34 + n, 0, (void *)&to, sizeof(to)) == 34 + n, "packet send");
}

static void do_peers(void)
{
	struct sockaddr_in a = addr("127.0.0.1", 7200), friend = addr("127.0.0.1", 7201);
	struct sockaddr_in unspec = { .sin_family = AF_UNSPEC };
	int rx = bound("127.0.0.1", 7200), f = bound(NULL, 7201), s = bound(NULL, 7202);

	CHECK(!connect(rx, (void *)&friend, sizeof(friend)), "connect");
	sendto(s, "stranger", 8, 0, (void *)&a, sizeof(a));
	sendto(f, "friend", 6, 0, (void *)&a, sizeof(a));
	CHECK(readable(rx, 3000), "nothing from the peer");
	CHECK(recv(rx, buf, 64, 0) == 6, "a connected socket received from a stranger");
	CHECK(!readable(rx, 300), "more than one datagram was delivered");
	CHECK(!connect(rx, (void *)&unspec, sizeof(unspec)), "disconnect (AF_UNSPEC) fails");
	CHECK(send(rx, "x", 1, 0) < 0 && errno == EDESTADDRREQ,
	      "after disconnect, send() must give EDESTADDRREQ");
	sendto(s, "stranger", 8, 0, (void *)&a, sizeof(a));
	CHECK(readable(rx, 3000) && recv(rx, buf, 64, 0) == 8,
	      "after disconnect the socket must hear anybody again");
}

static void do_hold(void)
{
	bound(NULL, 7300);
	printf("ready\n");
	fflush(stdout);
	pause();
}

static int usage(void)
{
	fprintf(stderr, "usage: see the top of mytptool.c\n");
	return 2;
}

int main(int argc, char **argv)
{
	const char *c = argc > 1 ? argv[1] : "";

	if (!strcmp(c, "ports"))
		do_ports();
	else if (!strcmp(c, "raw") && argc == 3)
		do_raw(atoi(argv[2]));
	else if (!strcmp(c, "send") && argc >= 5)
		do_send(argv[2], atoi(argv[3]), argv[4], argc > 5 ? atoi(argv[5]) : 0);
	else if (!strcmp(c, "server") && argc == 3)
		do_server(atoi(argv[2]));
	else if (!strcmp(c, "client") && argc == 5)
		do_client(argv[2], atoi(argv[3]), atoi(argv[4]));
	else if (!strcmp(c, "api"))
		do_api();
	else if (!strcmp(c, "count") && argc == 3)
		do_count(atoi(argv[2]));
	else if (!strcmp(c, "bad") && argc == 4)
		do_bad(argv[2], atoi(argv[3]));
	else if (!strcmp(c, "frame") && argc == 7)
		do_frame(argv[2], argv[3], argv[4], argv[5], atoi(argv[6]));
	else if (!strcmp(c, "peers"))
		do_peers();
	else if (!strcmp(c, "hold"))
		do_hold();
	else
		return usage();
	return 0;
}
