// SPDX-License-Identifier: GPL-2.0
/*
 * Leaves the controller the way a careless boot loader or a crashed driver
 * might: CC.EN=1 with an admin queue of size 0, which ends in CSTS.CFS.
 * A driver that does not disable the controller first cannot start it.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>

#define BAR0 "/sys/bus/pci/devices/0000:00:05.0/resource0"
#define REG(off) (*(volatile uint32_t *)(p + (off)))

int main(void)
{
	int fd = open(BAR0, O_RDWR | O_SYNC);
	char *p;

	if (fd < 0) {
		perror(BAR0);
		return 1;
	}
	p = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (p == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	REG(0x14) = 0;				/* CC: disable */
	usleep(10000);
	REG(0x24) = 0;				/* AQA */
	REG(0x28) = 0;				/* ASQ */
	REG(0x2c) = 0;
	REG(0x30) = 0;				/* ACQ */
	REG(0x34) = 0;
	REG(0x14) = 0x00460001;			/* CC: enable */
	usleep(10000);
	printf("CC 0x%08x CSTS 0x%x\n", REG(0x14), REG(0x1c));
	return 0;
}
