// SPDX-License-Identifier: GPL-2.0
/* /init: the first user process (PID 1). There is no shell and no busybox here. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

int main(void)
{
	/* TODO(1): print "init: hello from pid <pid>", then never return */

	/* TODO(2): mount proc and sysfs, print "init: kernel: ..." and "init: cpus online: ..." */

	/* TODO(3): run /child, wait for it, print "init: child <pid> exited with status <n>" */

	/* TODO(4): reap every other child too, then print "init: no children left" */

	/* TODO(5): flush everything and power the machine off */

	return 0;
}
