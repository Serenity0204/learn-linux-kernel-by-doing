// SPDX-License-Identifier: GPL-2.0
/* /child: a second program, started by your /init. */
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(void)
{
	/* TODO(3): print "child: pid=<pid> ppid=<ppid>" and exit with status 7 */

	/* TODO(4): before exiting, fork three grandchildren that outlive this process */

	return 0;
}
