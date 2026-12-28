// SPDX-License-Identifier: GPL-2.0
/*
 * eat MIB: use MIB mebibytes of anonymous memory, give back every page whose
 * page frame number is even, then wait to be killed.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	long page = sysconf(_SC_PAGESIZE);
	size_t size = (argc > 1 ? strtoul(argv[1], NULL, 0) : 16) << 20;
	size_t i, freed = 0;
	char *mem;
	int fd;

	mem = mmap(NULL, size, PROT_READ | PROT_WRITE,
		   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (mem == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	for (i = 0; i < size; i += page)
		mem[i] = 1;

	fd = open("/proc/self/pagemap", O_RDONLY);
	if (fd < 0) {
		perror("pagemap");
		return 1;
	}
	for (i = 0; i < size; i += page) {
		unsigned long long entry;
		off_t where = (uintptr_t)(mem + i) / page * sizeof(entry);

		if (pread(fd, &entry, sizeof(entry), where) != sizeof(entry))
			return 1;
		/* bit 63: present; bits 0..54: the page frame number */
		if ((entry >> 63) && !(entry & 1)) {
			madvise(mem + i, page, MADV_DONTNEED);
			freed++;
		}
	}
	close(fd);
	printf("ready: %zu pages used, %zu given back\n", size / page, freed);
	fflush(stdout);
	pause();
	return 0;
}
