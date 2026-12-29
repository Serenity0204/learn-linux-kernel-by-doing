// SPDX-License-Identifier: GPL-2.0
/*
 * eat MB [wait]: touch MB of anonymous memory.  With "wait", say so and sleep
 * until killed.  The tests copy it to other names (keeper, leak, ...).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	size_t len, i;
	char *p;

	if (argc < 2) {
		fprintf(stderr, "usage: %s MB [wait]\n", argv[0]);
		return 2;
	}
	len = strtoul(argv[1], NULL, 0) << 20;
	p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	for (i = 0; i < len; i += 4096)
		p[i] = 1;
	if (argc > 2 && !strcmp(argv[2], "wait")) {
		puts("ready");
		fflush(stdout);
		for (;;)
			pause();
	}
	return 0;
}
