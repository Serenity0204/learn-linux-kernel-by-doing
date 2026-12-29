// SPDX-License-Identifier: GPL-2.0
#include <linux/kernel.h>
#include <linux/string.h>

#include "memhunt.h"

/* Writes the numbers of "1,2,3" into out[0..max). Returns how many. */
static noinline int parse_list(const char *text, u32 *out, int max)
{
	char *end;
	int n = 0;

	while (*text && n <= max) {
		out[n++] = simple_strtoul(text, &end, 10);
		text = *end == ',' ? end + 1 : end;
	}
	return n;
}

noinline int limits_sum(const char *text)
{
	u32 limits[4];
	int i, n, sum = 0;

	n = parse_list(text, limits, ARRAY_SIZE(limits));
	for (i = 0; i < min_t(int, n, ARRAY_SIZE(limits)); i++)
		sum += limits[i];
	return sum;
}
