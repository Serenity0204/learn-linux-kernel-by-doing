// SPDX-License-Identifier: GPL-2.0
/* /init: the first user process (PID 1). There is no shell and no busybox here. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/wait.h>
#include <unistd.h>

static void show(const char *path, const char *label)
{
	char line[256];
	FILE *f = fopen(path, "r");

	if (!f || !fgets(line, sizeof(line), f)) {
		printf("init: cannot read %s\n", path);
	} else {
		line[strcspn(line, "\n")] = '\0';
		printf("init: %s: %s\n", label, line);
	}
	if (f)
		fclose(f);
}

int main(void)
{
	pid_t child, pid;
	int status;

	printf("init: hello from pid %d\n", getpid());

	if (mount("proc", "/proc", "proc", 0, NULL))
		perror("init: mount /proc");
	if (mount("sysfs", "/sys", "sysfs", 0, NULL))
		perror("init: mount /sys");
	show("/proc/version", "kernel");
	show("/sys/devices/system/cpu/online", "cpus online");

	fflush(stdout);
	child = fork();
	if (child == 0) {
		execl("/child", "child", (char *)NULL);
		perror("init: exec /child");
		_exit(127);
	}

	/* wait() fails with ECHILD once nothing is left, adopted processes included */
	for (;;) {
		pid = wait(&status);
		if (pid < 0 && errno == EINTR)
			continue;
		if (pid < 0)
			break;
		if (pid == child)
			printf("init: child %d exited with status %d\n", pid, WEXITSTATUS(status));
		else
			printf("init: reaped pid %d status %d\n", pid, WEXITSTATUS(status));
	}
	printf("init: no children left\n");

	fflush(stdout);
	sync();
	reboot(RB_POWER_OFF);
	perror("init: reboot");
	for (;;)
		pause();
}
