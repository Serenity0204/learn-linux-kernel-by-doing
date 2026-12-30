// SPDX-License-Identifier: GPL-2.0
/* PID 1 of the x86 case: load the module that crashes. */
#include <fcntl.h>
#include <stdio.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
	int fd = open("/lkdx.ko", O_RDONLY);

	if (fd < 0 || syscall(SYS_finit_module, fd, "", 0))
		perror("lkdx.ko");
	reboot(RB_POWER_OFF);
	return 1;
}
