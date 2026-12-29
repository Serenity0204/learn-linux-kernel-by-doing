// SPDX-License-Identifier: GPL-2.0
long min_array(const long *a, unsigned long n)
{
	long best = __LONG_MAX__;

	for (unsigned long i = 0; i < n; i++)
		if (a[i] < best)
			best = a[i];
	return best;
}
