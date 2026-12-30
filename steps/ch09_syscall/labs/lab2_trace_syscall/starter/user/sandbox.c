// SPDX-License-Identifier: GPL-2.0
/* sandbox program [args]: run a program that may not create directories. */
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>

static int install_filter(void)
{
	/*
	 * TODO(5): a seccomp filter that lets mkdirat() fail with EPERM and
	 * allows the rest. Check the architecture first.
	 */
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: sandbox program [arguments]\n");
		return 2;
	}
	if (install_filter()) {
		perror("seccomp");
		return 1;
	}
	execvp(argv[1], argv + 1);
	perror("execvp");
	return 127;
}
