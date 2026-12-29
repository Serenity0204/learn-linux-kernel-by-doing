// SPDX-License-Identifier: GPL-2.0
/*
 * A process with a mixed address space, for vmalist to look at.
 *   target INFO         set up mappings, write "pid addr..." to INFO, sleep
 *   target INFO churn   keep creating and removing mappings until killed
 */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static void *must_map(size_t len, int prot, int flags, int fd, long off)
{
	void *p = mmap(NULL, len, prot, flags, fd, off);

	if (p == MAP_FAILED) {
		perror("mmap");
		exit(1);
	}
	return p;
}

int main(int argc, char **argv)
{
	long pg = sysconf(_SC_PAGESIZE);
	char *anon, *ro, *priv, *shared, *gap;
	char tmp[256];
	FILE *f;
	int fd;

	if (argc < 2)
		return 2;
	anon = must_map(8 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	mprotect(anon + 2 * pg, pg, PROT_READ);			/* splits the VMA */
	ro = must_map(pg, PROT_READ, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

	fd = open("/tmp/target.dat", O_RDWR | O_CREAT, 0600);
	if (fd < 0 || ftruncate(fd, 8 * pg)) {
		perror("/tmp/target.dat");
		return 1;
	}
	priv = must_map(2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 2 * pg);
	shared = must_map(3 * pg, PROT_READ, MAP_SHARED, fd, 5 * pg);

	/* a hole that is certainly unmapped: map three pages, remove the middle */
	gap = must_map(3 * pg, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	munmap(gap + pg, pg);
	free(malloc(100));					/* make sure there is a heap */

	/* write INFO under another name first, so the reader never sees half of it */
	snprintf(tmp, sizeof(tmp), "%s.tmp", argv[1]);
	f = fopen(tmp, "w");
	if (!f) {
		perror(tmp);
		return 1;
	}
	fprintf(f, "%d %lx %lx %lx %lx\n", getpid(), (unsigned long)anon + 2 * pg + 16,
		(unsigned long)priv, (unsigned long)gap + pg, (unsigned long)shared);
	fclose(f);
	rename(tmp, argv[1]);
	(void)ro;

	if (argc > 2 && !strcmp(argv[2], "churn")) {
		for (;;) {
			char *p = must_map(64 * pg, PROT_READ | PROT_WRITE,
					   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			int i;

			for (i = 1; i < 64; i += 2)
				mprotect(p + i * pg, pg, PROT_NONE);
			munmap(p, 64 * pg);
		}
	}
	for (;;)
		pause();
}
