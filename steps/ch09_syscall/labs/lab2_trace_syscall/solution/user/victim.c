// SPDX-License-Identifier: GPL-2.0
/* A program with known system calls, to be traced. Do not change. */
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(void)
{
	syscall(SYS_openat, AT_FDCWD, "/no/such/file", O_RDONLY);
	syscall(SYS_write, 1, "victim\n", 7);
	syscall(SYS_close, -1);
	syscall(SYS_getppid);
	return 3;
}
