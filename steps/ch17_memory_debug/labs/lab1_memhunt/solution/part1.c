// SPDX-License-Identifier: GPL-2.0
#include <linux/slab.h>
#include <linux/string.h>

#include "memhunt.h"

/* One more byte than strlen(): the terminator needs room too. */
noinline char *label_dup(const char *name)
{
	size_t len = strlen(name);
	char *s = kmalloc(len + 1, GFP_KERNEL);

	if (!s)
		return NULL;
	memcpy(s, name, len);
	s[len] = '\0';
	return s;
}
