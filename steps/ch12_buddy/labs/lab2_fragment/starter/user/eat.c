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

	/*
	 * TODO(4): /proc/self/pagemap has one u64 for every virtual page:
	 * bit 63 says "present", bits 0..54 are the page frame number.
	 * Give back (MADV_DONTNEED) the pages with an even frame number
	 * and count them in freed.
	 */
	(void)fd;
	printf("ready: %zu pages used, %zu given back\n", size / page, freed);
	fflush(stdout);
	pause();
	return 0;
}
