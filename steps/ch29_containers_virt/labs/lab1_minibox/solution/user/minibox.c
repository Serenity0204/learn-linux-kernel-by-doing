// SPDX-License-Identifier: GPL-2.0
/*
 * minibox: a container in one file.
 *
 * minibox [-h name] [-r rootfs] [-n] [-c cgroup] [-p pids] [-m bytes]
 *         [-q "quota period"] -- command [args...]
 */
#define _GNU_SOURCE
#include <err.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

#define HOST_ADDR "10.29.0.1/24"
#define BOX_ADDR  "10.29.0.2/24"

struct box {
	const char *hostname;
	const char *rootfs;	/* NULL: keep the root of the host */
	const char *cgroup;	/* NULL: stay in the cgroup of the parent */
	const char *pids_max;
	const char *memory_max;
	const char *cpu_max;
	int net;
	int go[2];		/* the child waits here until the parent is done */
	char **argv;
};

/* Runs a command made from a format string; dies if it fails. */
static void run(const char *fmt, ...)
{
	char cmd[256];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(cmd, sizeof(cmd), fmt, ap);
	va_end(ap);
	if (system(cmd) != 0)
		errx(1, "command failed: %s", cmd);
}

/* Writes a string into the file dir/name, as "echo value > file" does. */
static void write_file(const char *dir, const char *name, const char *value)
{
	char path[256];
	int fd;

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	fd = open(path, O_WRONLY);
	if (fd < 0)
		err(1, "open %s", path);
	if (write(fd, value, strlen(value)) < 0)
		err(1, "write \"%s\" to %s", value, path);
	close(fd);
}

/* Steps 4 and 5: a new cgroup, its limits, and the child inside it. */
static void setup_cgroup(const struct box *box, pid_t child, char *dir,
			 size_t size)
{
	char pid[16];

	/* the files of a controller exist only if the parent hands it down */
	write_file("/sys/fs/cgroup", "cgroup.subtree_control",
		   "+cpu +memory +pids");
	snprintf(dir, size, "/sys/fs/cgroup/%s", box->cgroup);
	if (mkdir(dir, 0755))
		err(1, "mkdir %s", dir);
	if (box->pids_max)
		write_file(dir, "pids.max", box->pids_max);
	if (box->memory_max) {
		write_file(dir, "memory.max", box->memory_max);
		/* without this the group would swap instead of being killed */
		if (!access("/proc/swaps", F_OK))
			write_file(dir, "memory.swap.max", "0");
	}
	if (box->cpu_max)
		write_file(dir, "cpu.max", box->cpu_max);
	snprintf(pid, sizeof(pid), "%d", child);
	write_file(dir, "cgroup.procs", pid);
}

/* Step 3: the host end of the cable stays here, the other end moves in. */
static void setup_veth(pid_t child)
{
	run("ip link add mb%d type veth peer name mbp%d", child, child);
	run("ip link set mbp%d netns %d name eth0", child, child);
	run("ip addr add " HOST_ADDR " dev mb%d", child);
	run("ip link set mb%d up", child);
}

/* Step 2: make rootfs the root and drop every mount of the host. */
static void enter_rootfs(const char *rootfs)
{
	/* pivot_root() wants a mount point, a plain directory is not enough */
	if (mount(rootfs, rootfs, NULL, MS_BIND | MS_REC, NULL))
		err(1, "bind mount %s", rootfs);
	if (chdir(rootfs))
		err(1, "chdir %s", rootfs);
	/* "." and ".": the old root ends up stacked on top of the new one */
	if (syscall(SYS_pivot_root, ".", "."))
		err(1, "pivot_root");
	if (umount2(".", MNT_DETACH))
		err(1, "unmount the old root");
	if (chdir("/"))
		err(1, "chdir /");
}

/* The child: PID 1 of the new PID namespace. */
static int box_main(void *arg)
{
	struct box *box = arg;
	char byte;

	close(box->go[1]);
	if (read(box->go[0], &byte, 1) != 1)
		errx(1, "the parent gave up");
	close(box->go[0]);

	if (sethostname(box->hostname, strlen(box->hostname)))
		err(1, "sethostname");
	/* nothing mounted from here on may show up on the host */
	if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL))
		err(1, "make / private");
	if (box->net) {
		run("ip link set lo up");
		run("ip addr add " BOX_ADDR " dev eth0");
		run("ip link set eth0 up");
	}
	if (box->rootfs)
		enter_rootfs(box->rootfs);
	/* /proc shows the PID namespace of whoever mounted it */
	if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL))
		err(1, "mount /proc");
	execvp(box->argv[0], box->argv);
	err(127, "exec %s", box->argv[0]);
}

int main(int argc, char **argv)
{
	static char stack[1 << 20];
	struct box box = { .hostname = "minibox" };
	int flags = CLONE_NEWUTS | CLONE_NEWPID | CLONE_NEWNS | CLONE_NEWIPC;
	char cgdir[256] = "";
	int opt, status;
	pid_t child;

	while ((opt = getopt(argc, argv, "+h:r:nc:p:m:q:")) != -1) {
		switch (opt) {
		case 'h':
			box.hostname = optarg;
			break;
		case 'r':
			box.rootfs = optarg;
			break;
		case 'n':
			box.net = 1;
			break;
		case 'c':
			box.cgroup = optarg;
			break;
		case 'p':
			box.pids_max = optarg;
			break;
		case 'm':
			box.memory_max = optarg;
			break;
		case 'q':
			box.cpu_max = optarg;
			break;
		default:
			return 2;
		}
	}
	box.argv = argv + optind;
	if (!box.argv[0])
		errx(2, "no command");
	if (box.net)
		flags |= CLONE_NEWNET;

	if (pipe2(box.go, O_CLOEXEC))
		err(1, "pipe");
	/* the stack grows down: pass its top */
	child = clone(box_main, stack + sizeof(stack), flags | SIGCHLD, &box);
	if (child < 0)
		err(1, "clone");
	close(box.go[0]);

	/* everything that must be true before the command starts */
	if (box.net)
		setup_veth(child);
	if (box.cgroup)
		setup_cgroup(&box, child, cgdir, sizeof(cgdir));
	if (write(box.go[1], "g", 1) != 1)
		err(1, "wake the child");

	if (waitpid(child, &status, 0) < 0)
		err(1, "waitpid");
	/* its PID 1 is gone, so is every process of the box: the group is empty */
	if (box.cgroup && rmdir(cgdir))
		warn("rmdir %s", cgdir);
	if (WIFSIGNALED(status))
		return 128 + WTERMSIG(status);
	return WEXITSTATUS(status);
}
