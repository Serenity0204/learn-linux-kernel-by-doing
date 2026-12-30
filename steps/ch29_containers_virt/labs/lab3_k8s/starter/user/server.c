// SPDX-License-Identifier: GPL-2.0
/*
 * A very small HTTP service to deploy. Given: you write the image and the
 * manifests around it. It serves one request at a time on port 8080.
 *
 * /healthz    200, or 500 after /hang          (for the liveness probe)
 * /readyz     200, or 503 after /ready/off     (for the readiness probe)
 * /info       what the kernel says about this process and its limits
 * /burn?N     keep the CPU busy for N milliseconds
 * /eat?N      allocate N MiB and keep them
 */
#define _GNU_SOURCE
#include <err.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int healthy = 1, ready = 1;

/* The first line of a file, or NULL. */
static const char *line_of(const char *path)
{
	static char line[128];
	FILE *f = fopen(path, "r");

	if (!f)
		return NULL;
	if (!fgets(line, sizeof(line), f))
		line[0] = '\0';
	fclose(f);
	line[strcspn(line, "\n")] = '\0';
	return line;
}

static void show(FILE *out, const char *name, const char *path)
{
	const char *value = line_of(path);

	if (value)
		fprintf(out, "%-18s %-22s %s\n", name, value, path);
}

/* A line "key value" of a file such as cpu.stat. */
static void show_stat(FILE *out, const char *path, const char *key)
{
	char line[128];
	FILE *f = fopen(path, "r");

	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\n")] = '\0';
		if (!strncmp(line, key, strlen(key)) && line[strlen(key)] == ' ')
			fprintf(out, "%-18s %-22s %s\n", key,
				line + strlen(key) + 1, path);
	}
	fclose(f);
}

/* Inside the container these paths show the group of the container. */
static void info(FILE *out)
{
	char host[64] = "";
	int v2 = !access("/sys/fs/cgroup/cgroup.controllers", F_OK);

	gethostname(host, sizeof(host) - 1);
	fprintf(out, "%-18s %s\n", "hostname", host);
	fprintf(out, "%-18s %d\n", "pid", getpid());
	fprintf(out, "%-18s %d\n", "uid", getuid());
	fprintf(out, "%-18s %s\n", "cgroup", v2 ? "v2" : "v1");
	show(out, "oom_score_adj", "/proc/self/oom_score_adj");
	if (v2) {
		show(out, "cpu.max", "/sys/fs/cgroup/cpu.max");
		show(out, "cpu.weight", "/sys/fs/cgroup/cpu.weight");
		show(out, "memory.max", "/sys/fs/cgroup/memory.max");
		show_stat(out, "/sys/fs/cgroup/cpu.stat", "nr_throttled");
		return;
	}
	show(out, "cpu.cfs_quota_us", "/sys/fs/cgroup/cpu/cpu.cfs_quota_us");
	show(out, "cpu.cfs_period_us", "/sys/fs/cgroup/cpu/cpu.cfs_period_us");
	show(out, "cpu.shares", "/sys/fs/cgroup/cpu/cpu.shares");
	show(out, "memory.max",
	     "/sys/fs/cgroup/memory/memory.limit_in_bytes");
	show_stat(out, "/sys/fs/cgroup/cpu/cpu.stat", "nr_throttled");
}

static void burn(long ms)
{
	struct timespec start, now;

	clock_gettime(CLOCK_MONOTONIC, &start);
	do {
		clock_gettime(CLOCK_MONOTONIC, &now);
	} while ((now.tv_sec - start.tv_sec) * 1000 +
		 (now.tv_nsec - start.tv_nsec) / 1000000 < ms);
}

static int eat(long mib)
{
	char *p = malloc((size_t)mib << 20);

	if (!p)
		return 500;
	/* memory is charged when it is written, not when it is allocated */
	memset(p, 1, (size_t)mib << 20);
	/* or the compiler drops memory nobody reads, and the memset with it */
	asm volatile("" : : "r"(p) : "memory");
	return 200;
}

static int handle(const char *path, FILE *body)
{
	long n = strchr(path, '?') ? atol(strchr(path, '?') + 1) : 0;

	if (!strcmp(path, "/healthz"))
		return healthy ? 200 : 500;
	if (!strcmp(path, "/readyz"))
		return ready ? 200 : 503;
	if (!strcmp(path, "/hang"))
		healthy = 0;
	else if (!strcmp(path, "/ready/off"))
		ready = 0;
	else if (!strcmp(path, "/ready/on"))
		ready = 1;
	else if (!strcmp(path, "/info"))
		info(body);
	else if (!strncmp(path, "/burn?", 6))
		burn(n);
	else if (!strncmp(path, "/eat?", 5))
		return eat(n);
	else
		return 404;
	return 200;
}

static void quit(int sig)
{
	_exit(0);
}

static void serve(int conn)
{
	char request[512] = "", path[128] = "", *text = NULL;
	size_t len = 0;
	FILE *body;
	int status;

	if (read(conn, request, sizeof(request) - 1) <= 0 ||
	    sscanf(request, "GET %127s", path) != 1)
		return;
	body = open_memstream(&text, &len);
	status = handle(path, body);
	fclose(body);
	dprintf(conn,
		"HTTP/1.1 %d x\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n%s",
		status, len, text);
	free(text);
}

int main(void)
{
	struct sockaddr_in addr = {
		.sin_family = AF_INET,
		.sin_port = htons(8080),
	};
	int fd, conn, one = 1;

	/* PID 1 of a namespace ignores a signal it has no handler for */
	signal(SIGTERM, quit);
	signal(SIGPIPE, SIG_IGN);
	fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0)
		err(1, "socket");
	setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
	if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) || listen(fd, 16))
		err(1, "port 8080");
	for (;;) {
		conn = accept(fd, NULL, NULL);
		if (conn < 0)
			continue;
		serve(conn);
		close(conn);
	}
}
