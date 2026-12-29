// SPDX-License-Identifier: GPL-2.0
/* A small library module that other modules call. */
#include <linux/export.h>
#include <linux/module.h>

#include "lkdmath.h"

long lkd_sum(const long *v, unsigned int n)
{
	long sum = 0;
	unsigned int i;

	for (i = 0; i < n; i++)
		sum += v[i];
	return sum;
}
EXPORT_SYMBOL_GPL(lkd_sum);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Lab 06/2: a library module");
