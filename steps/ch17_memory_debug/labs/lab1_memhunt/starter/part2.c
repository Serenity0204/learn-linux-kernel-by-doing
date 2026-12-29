// SPDX-License-Identifier: GPL-2.0
#include <linux/compiler.h>

#include "memhunt.h"

noinline u32 samples_sum(const u32 *samples, int n)
{
	u32 sum = 0;
	int i;

	for (i = 0; i <= n; i++)
		sum += samples[i];
	return sum;
}
