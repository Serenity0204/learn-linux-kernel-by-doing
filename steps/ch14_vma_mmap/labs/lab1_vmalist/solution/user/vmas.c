// SPDX-License-Identifier: GPL-2.0
/*
 * vmas PID [ADDR]: ask /proc/lkd_vmas and print the answer.
 * The write and the read must use the same open file.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	char buf[4096], req[64];
	ssize_t n;
	int fd;

	if (argc < 2) {
		fprintf(stderr, "usage: vmas PID [ADDR]\n");
		return 2;
	}
	fd = open("/proc/lkd_vmas", O_RDWR);
	if (fd < 0) {
		perror("/proc/lkd_vmas");
		return 1;
	}
	snprintf(req, sizeof(req), "%s %s", argv[1], argc > 2 ? argv[2] : "");
	if (write(fd, req, strlen(req)) < 0) {
		perror("write");
		return 1;
	}
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		fwrite(buf, 1, n, stdout);
	if (n < 0) {
		printf("error: %s\n", strerror(errno));
		return 1;
	}
	return 0;
}
