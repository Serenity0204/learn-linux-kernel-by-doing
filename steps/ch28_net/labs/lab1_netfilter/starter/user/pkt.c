// SPDX-License-Identifier: GPL-2.0
/*
 * Test helper (nothing to change).
 * pkt send IF DSTMAC SRCIP DSTIP DPORT COUNT [-s PAYLOAD] [-o] [-f]
 *     builds Ethernet+IPv4+UDP frames itself and sends them through a packet socket.
 *     -o: add 4 bytes of IP options   -f: make it a non-first fragment
 *     Frames of 4096 bytes and more arrive with only the Ethernet header linear.
 * pkt recv PORT MS
 *     counts UDP datagrams until nothing has arrived for MS milliseconds.
 */
#include <arpa/inet.h>
#include <net/ethernet.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <netinet/udp.h>
#include <netpacket/packet.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static unsigned short ip_sum(const void *p, int len)
{
	const unsigned short *w = p;
	unsigned int sum = 0;

	for (; len > 1; len -= 2)
		sum += *w++;
	sum = (sum & 0xffff) + (sum >> 16);
	sum += sum >> 16;
	return ~sum;
}

static int do_send(int argc, char **argv)
{
	static unsigned char frame[16000];
	int size = 100, opt = 0, frag = 0, count, i, n, fd, ihl, len;
	struct sockaddr_ll to = { .sll_family = AF_PACKET };
	struct ether_header *eh = (void *)frame;
	struct iphdr *ip = (void *)(frame + 14);
	struct udphdr *uh;
	unsigned int m[6];

	for (i = 8; i < argc; i++) {
		if (!strcmp(argv[i], "-s"))
			size = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-o"))
			opt = 4;
		else if (!strcmp(argv[i], "-f"))
			frag = 1;
	}
	n = sscanf(argv[3], "%x:%x:%x:%x:%x:%x",
		   &m[0], &m[1], &m[2], &m[3], &m[4], &m[5]);
	if (size < 8 || size > 8900 || n != 6)
		return 2;
	for (i = 0; i < 6; i++)
		eh->ether_dhost[i] = m[i];
	eh->ether_type = htons(ETHERTYPE_IP);
	ihl = 20 + opt;
	len = ihl + 8 + size;
	ip->version = 4;
	ip->ihl = ihl / 4;
	ip->tot_len = htons(len);
	ip->frag_off = htons(frag ? 100 : 0);
	ip->ttl = 64;
	ip->protocol = IPPROTO_UDP;
	ip->saddr = inet_addr(argv[4]);
	ip->daddr = inet_addr(argv[5]);
	memset(frame + 34, 1, opt);	/* IP option "no operation" */
	ip->check = ip_sum(ip, ihl);
	uh = (void *)(frame + 14 + ihl);
	uh->source = htons(40000);
	uh->dest = htons(atoi(argv[6]));
	uh->len = htons(8 + size);
	uh->check = 0;			/* allowed for UDP over IPv4 */
	count = atoi(argv[7]);

	fd = socket(AF_PACKET, SOCK_RAW, htons(ETHERTYPE_IP));
	to.sll_ifindex = if_nametoindex(argv[2]);
	if (fd < 0 || !to.sll_ifindex) {
		perror("pkt");
		return 1;
	}
	for (i = 0; i < count; i++) {
		if (sendto(fd, frame, 14 + len, 0, (void *)&to, sizeof(to)) < 0) {
			perror("sendto");
			return 1;
		}
		if (i % 64 == 63)
			usleep(1000);	/* do not overrun the receiver */
	}
	return 0;
}

static int do_recv(int port, int ms)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
	int fd = socket(AF_INET, SOCK_DGRAM, 0), big = 8 << 20, n = 0;
	struct pollfd p = { .fd = fd, .events = POLLIN };
	static char buf[16000];

	setsockopt(fd, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof(big));
	if (bind(fd, (void *)&a, sizeof(a))) {
		perror("bind");
		return 1;
	}
	printf("ready\n");
	fflush(stdout);
	/* the first packet may take a while */
	if (poll(&p, 1, ms * 4) == 1)
		do {
			if (recv(fd, buf, sizeof(buf), 0) >= 0)
				n++;
		} while (poll(&p, 1, ms) == 1);
	printf("%d\n", n);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc >= 8 && !strcmp(argv[1], "send"))
		return do_send(argc, argv);
	if (argc == 4 && !strcmp(argv[1], "recv"))
		return do_recv(atoi(argv[2]), atoi(argv[3]));
	fprintf(stderr, "usage: see the top of pkt.c\n");
	return 2;
}
