// SPDX-License-Identifier: GPL-2.0
/* /child: a second program, started by your /init. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void)
{
	int i;

	printf("child: pid=%d ppid=%d\n", getpid(), getppid());
	fflush(stdout);

	for (i = 1; i <= 3; i++) {
		if (fork() == 0) {
			/* wait until the parent is gone and PID 1 has adopted us */
			while (getppid() != 1)
				usleep(1000);
			printf("grandchild: pid=%d new ppid=%d\n", getpid(), getppid());
			exit(i);
		}
	}
	return 7;
}
