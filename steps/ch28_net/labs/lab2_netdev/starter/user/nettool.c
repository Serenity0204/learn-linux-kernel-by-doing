// SPDX-License-Identifier: GPL-2.0
/*
 * Test helper (nothing to change).
 * nettool stats IF                what "ethtool -i IF" and "ethtool -S IF" would print
 * nettool sink PORT               TCP server: receive, check the pattern, print the size
 * nettool send IP PORT BYTES      TCP client
 * nettool udprecv PORT            count datagrams until it is quiet for 2 seconds
 * nettool udpsend IP PORT N SIZE  send N datagrams as fast as possible
 */
#include <arpa/inet.h>
#include <linux/ethtool.h>
#include <linux/sockios.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

static unsigned char buf[65536];

static int ethtool(int fd, const char *ifname, void *arg)
{
	struct ifreq ifr = { 0 };

	snprintf(ifr.ifr_name, IFNAMSIZ, "%s", ifname);
	ifr.ifr_data = arg;
	return ioctl(fd, SIOCETHTOOL, &ifr);
}

static int do_stats(const char *ifname)
{
	struct ethtool_drvinfo info = { .cmd = ETHTOOL_GDRVINFO };
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	struct ethtool_gstrings *names;
	struct ethtool_stats *stats;
	unsigned int i, n;

	if (ethtool(fd, ifname, &info)) {
		perror("ETHTOOL_GDRVINFO");
		return 1;
	}
	printf("driver: %s\n", info.driver);
	n = info.n_stats;
	if (!n) {
		printf("no statistics\n");
		return 1;
	}
	names = calloc(1, sizeof(*names) + n * ETH_GSTRING_LEN);
	stats = calloc(1, sizeof(*stats) + n * 8);
	names->cmd = ETHTOOL_GSTRINGS;
	names->string_set = ETH_SS_STATS;
	names->len = n;
	stats->cmd = ETHTOOL_GSTATS;
	stats->n_stats = n;
	if (ethtool(fd, ifname, names) || ethtool(fd, ifname, stats)) {
		perror("ethtool statistics");
		return 1;
	}
	for (i = 0; i < n; i++)
		printf("%.32s: %llu\n", (char *)names->data + i * ETH_GSTRING_LEN,
		       (unsigned long long)stats->data[i]);
	return 0;
}

static struct sockaddr_in addr(const char *ip, const char *port)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(atoi(port)) };

	a.sin_addr.s_addr = ip ? inet_addr(ip) : htonl(INADDR_ANY);
	return a;
}

static int do_sink(const char *port)
{
	struct sockaddr_in a = addr(NULL, port);
	int s = socket(AF_INET, SOCK_STREAM, 0), c, one = 1;
	unsigned long total = 0, i;
	ssize_t n;

	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(s, (void *)&a, sizeof(a)) || listen(s, 1)) {
		perror("sink");
		return 1;
	}
	printf("ready\n");
	fflush(stdout);
	c = accept(s, NULL, NULL);
	while ((n = read(c, buf, sizeof(buf))) > 0) {
		for (i = 0; i < (unsigned long)n; i++, total++)
			if (buf[i] != (unsigned char)(total % 251)) {
				printf("wrong byte at %lu\n", total);
				return 1;
			}
	}
	printf("%lu\n", total);
	return n < 0;
}

static int do_send(const char *ip, const char *port, unsigned long bytes)
{
	struct sockaddr_in a = addr(ip, port);
	int s = socket(AF_INET, SOCK_STREAM, 0);
	unsigned long total = 0, i, len;
	ssize_t n;

	if (connect(s, (void *)&a, sizeof(a))) {
		perror("connect");
		return 1;
	}
	while (total < bytes) {
		len = bytes - total < sizeof(buf) ? bytes - total : sizeof(buf);
		for (i = 0; i < len; i++)
			buf[i] = (total + i) % 251;
		n = write(s, buf, len);
		if (n <= 0) {
			perror("write");
			return 1;
		}
		total += n;
	}
	close(s);
	return 0;
}

static int do_udprecv(const char *port)
{
	struct sockaddr_in a = addr(NULL, port);
	int s = socket(AF_INET, SOCK_DGRAM, 0), big = 8 << 20, n = 0;
	struct pollfd p = { .fd = s, .events = POLLIN };

	setsockopt(s, SOL_SOCKET, SO_RCVBUFFORCE, &big, sizeof(big));
	if (bind(s, (void *)&a, sizeof(a))) {
		perror("bind");
		return 1;
	}
	printf("ready\n");
	fflush(stdout);
	if (poll(&p, 1, 10000) == 1)
		do {
			if (recv(s, buf, sizeof(buf), 0) >= 0)
				n++;
		} while (poll(&p, 1, 2000) == 1);
	printf("%d\n", n);
	return 0;
}

static int do_udpsend(const char *ip, const char *port, int count, int size)
{
	struct sockaddr_in a = addr(ip, port);
	int s = socket(AF_INET, SOCK_DGRAM, 0), i;

	for (i = 0; i < count; i++)
		if (sendto(s, buf, size, 0, (void *)&a, sizeof(a)) != size) {
			perror("sendto");
			return 1;
		}
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "stats"))
		return do_stats(argv[2]);
	if (argc == 3 && !strcmp(argv[1], "sink"))
		return do_sink(argv[2]);
	if (argc == 5 && !strcmp(argv[1], "send"))
		return do_send(argv[2], argv[3], strtoul(argv[4], NULL, 0));
	if (argc == 3 && !strcmp(argv[1], "udprecv"))
		return do_udprecv(argv[2]);
	if (argc == 6 && !strcmp(argv[1], "udpsend"))
		return do_udpsend(argv[2], argv[3], atoi(argv[4]), atoi(argv[5]));
	fprintf(stderr, "usage: see the top of nettool.c\n");
	return 2;
}
