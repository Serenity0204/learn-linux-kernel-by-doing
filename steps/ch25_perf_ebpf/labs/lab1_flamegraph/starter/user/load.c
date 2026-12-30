// SPDX-License-Identifier: GPL-2.0
/* load [records]: writes that many 64-byte records to /dev/hotlog and checks the sum */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define REC 64
#define KINDS 16	/* the records repeat with this period */

static uint32_t crc32_of(const uint8_t *p, size_t len)
{
	uint32_t c = ~0u;
	int k;

	while (len--) {
		c ^= *p++;
		for (k = 0; k < 8; k++)
			c = c & 1 ? 0xedb88320 ^ (c >> 1) : c >> 1;
	}
	return ~c;
}

int main(int argc, char **argv)
{
	long i, n = argc > 1 ? atol(argv[1]) : 20000;
	unsigned long long got_n, before_n = 0;
	unsigned int got_sum, before_sum = 0;
	uint8_t rec[KINDS][REC];
	uint32_t crc[KINDS], sum = 0;
	char line[48] = "";
	int fd;

	for (i = 0; i < KINDS; i++) {
		memset(rec[i], 'a' + i, REC);
		crc[i] = crc32_of(rec[i], REC);
	}
	fd = open("/dev/hotlog", O_RDWR);
	if (fd < 0) {
		perror("/dev/hotlog");
		return 1;
	}
	if (read(fd, line, sizeof(line) - 1) <= 0 ||
	    sscanf(line, "%llu %u", &before_n, &before_sum) != 2)
		return 1;
	for (i = 0; i < n; i++) {
		if (write(fd, rec[i % KINDS], REC) != REC) {
			perror("write");
			return 1;
		}
		sum += crc[i % KINDS];
	}
	memset(line, 0, sizeof(line));
	if (pread(fd, line, sizeof(line) - 1, 0) <= 0 ||
	    sscanf(line, "%llu %u", &got_n, &got_sum) != 2)
		return 1;
	if (got_n - before_n != (unsigned long long)n ||
	    (uint32_t)(got_sum - before_sum) != sum) {
		printf("WRONG: the driver counted %llu records, or the sum differs\n",
		       got_n - before_n);
		return 1;
	}
	printf("ok: %ld records, checksum matches\n", n);
	return 0;
}
