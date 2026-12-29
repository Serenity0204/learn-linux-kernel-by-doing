// SPDX-License-Identifier: GPL-2.0
/*
 * Reads one 32-bit controller register through sysfs, without any driver:
 *	reg <offset>
 * The tests use it to check the hardware state independently of mynvme.
 * Without a driver, "echo 1 > .../enable" first.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#define BAR0 "/sys/bus/pci/devices/0000:00:05.0/resource0"

int main(int argc, char **argv)
{
	unsigned long off;
	char *p;
	int fd;

	if (argc != 2) {
		fprintf(stderr, "usage: reg <offset>\n");
		return 1;
	}
	off = strtoul(argv[1], NULL, 0);
	if (off >= 8192 || off % 4) {
		fprintf(stderr, "reg: bad offset\n");
		return 1;
	}
	fd = open(BAR0, O_RDONLY | O_SYNC);
	if (fd < 0) {
		perror(BAR0);
		return 1;
	}
	p = mmap(NULL, 8192, PROT_READ, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	printf("0x%08x\n", *(volatile uint32_t *)(p + off));
	return 0;
}
