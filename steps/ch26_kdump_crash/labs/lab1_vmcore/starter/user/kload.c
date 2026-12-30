// SPDX-License-Identifier: GPL-2.0
/*
 * Loads the capture kernel, like "kexec -p -s": the kernel reads the two files
 * itself and copies them into the memory reserved by crashkernel=.
 *
 *   kload <Image> <initrd> <command line>
 */
#include <fcntl.h>
#include <linux/kexec.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	int kernel, initrd;

	if (argc != 4) {
		fprintf(stderr, "usage: %s Image initrd cmdline\n", argv[0]);
		return 2;
	}
	kernel = open(argv[1], O_RDONLY);
	initrd = open(argv[2], O_RDONLY);
	if (kernel < 0 || initrd < 0) {
		perror("open");
		return 1;
	}
	/*
	 * TODO(1): call the system call kexec_file_load (there is no C library
	 * wrapper, use syscall()). See "man 2 kexec_file_load": which flag says
	 * "this is the kernel to start after a crash"? Is the closing NUL part of
	 * the length of the command line? Report errors with perror().
	 */
	fprintf(stderr, "kload: nothing is loaded yet\n");
	return 1;
}
