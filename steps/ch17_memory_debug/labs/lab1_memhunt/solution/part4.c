// SPDX-License-Identifier: GPL-2.0
#include <linux/errno.h>
#include <linux/slab.h>
#include <linux/string.h>

#include "memhunt.h"

#define XFER_MAX 1024

struct xfer {
	u8 *buf;
	size_t len;
};

static noinline int xfer_setup(struct xfer *x, size_t len)
{
	x->buf = kmalloc(XFER_MAX, GFP_KERNEL);
	if (!x->buf)
		return -ENOMEM;
	if (len > XFER_MAX) {
		/* the caller frees it, on success and on failure */
		return -EINVAL;
	}
	x->len = len;
	return 0;
}

noinline int xfer_run(size_t len)
{
	struct xfer x = { };
	int ret;

	ret = xfer_setup(&x, len);
	if (ret)
		goto out;
	memset(x.buf, 0, x.len);
out:
	kfree(x.buf);
	return ret;
}
