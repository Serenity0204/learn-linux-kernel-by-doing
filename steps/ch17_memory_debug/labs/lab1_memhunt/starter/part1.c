// SPDX-License-Identifier: GPL-2.0
#include <linux/slab.h>
#include <linux/string.h>

#include "memhunt.h"

noinline char *label_dup(const char *name)
{
	size_t len = strlen(name);
	char *s = kmalloc(len, GFP_KERNEL);

	if (!s)
		return NULL;
	memcpy(s, name, len);
	s[len] = '\0';
	return s;
}
