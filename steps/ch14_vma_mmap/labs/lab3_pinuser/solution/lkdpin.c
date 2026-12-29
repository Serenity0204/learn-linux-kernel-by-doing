// SPDX-License-Identifier: GPL-2.0
/*
 * lkdpin: /dev/lkdpin writes into user memory from the kernel without
 * copy_to_user(): it pins the pages and maps them into the kernel.
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sched/mm.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

#include "lkdpin.h"

/* A pinned user buffer. */
struct pinned {
	struct page **pages;
	unsigned long npages;
	void *vaddr;		/* kernel address of the first user byte */
	size_t len;
};

/* One per open file: the registered buffer, if any. */
struct pin_file {
	struct mutex lock;	/* protects the fields below */
	struct pinned buf;	/* buf.pages is NULL when nothing is registered */
	struct mm_struct *mm;	/* whose locked_vm we charged */
};

static void unpin_buf(struct pinned *p)
{
	vunmap((void *)((unsigned long)p->vaddr & PAGE_MASK));
	/* we wrote to the pages: mark them dirty, or the data may be lost */
	unpin_user_pages_dirty_lock(p->pages, p->npages, true);
	kvfree(p->pages);
	p->pages = NULL;
}

static int pin_buf(struct pinned *p, const struct lkdp_buf *req, unsigned int flags)
{
	unsigned long start = untagged_addr(req->addr);
	unsigned long off = offset_in_page(start);
	long pinned;
	void *map;
	int ret;

	/* check before doing arithmetic with user numbers */
	if (!req->len || req->len > LKDP_MAX_LEN)
		return -EINVAL;
	if (!access_ok(u64_to_user_ptr(req->addr), req->len))
		return -EFAULT;

	p->len = req->len;
	p->npages = DIV_ROUND_UP(off + req->len, PAGE_SIZE);
	p->pages = kvmalloc_array(p->npages, sizeof(*p->pages), GFP_KERNEL);
	if (!p->pages)
		return -ENOMEM;

	pinned = pin_user_pages_fast(start - off, p->npages, flags, p->pages);
	if (pinned != p->npages) {
		/* some pages are not there or may not be written */
		ret = pinned < 0 ? pinned : -EFAULT;
		if (pinned > 0)
			unpin_user_pages(p->pages, pinned);
		goto err_free;
	}

	/* the pages are scattered in physical memory: make them look contiguous */
	map = vmap(p->pages, p->npages, VM_MAP, PAGE_KERNEL);
	if (!map) {
		ret = -ENOMEM;
		goto err_unpin;
	}
	p->vaddr = map + off;
	return 0;

err_unpin:
	unpin_user_pages(p->pages, p->npages);
err_free:
	kvfree(p->pages);
	p->pages = NULL;
	return ret;
}

static void unregister_locked(struct pin_file *pf)
{
	unsigned long npages = pf->buf.npages;

	if (!pf->buf.pages)
		return;
	unpin_buf(&pf->buf);
	/* the process may already have exited: then there is nothing to undo */
	if (mmget_not_zero(pf->mm)) {
		account_locked_vm(pf->mm, npages, false);
		mmput(pf->mm);
	}
	mmdrop(pf->mm);
	pf->mm = NULL;
}

static long do_register(struct pin_file *pf, const struct lkdp_buf *req)
{
	int ret;

	guard(mutex)(&pf->lock);
	if (pf->buf.pages)
		return -EBUSY;
	/* FOLL_LONGTERM: we keep the pages for as long as user space wants */
	ret = pin_buf(&pf->buf, req, FOLL_WRITE | FOLL_LONGTERM);
	if (ret)
		return ret;
	/* pinned memory counts against RLIMIT_MEMLOCK */
	ret = account_locked_vm(current->mm, pf->buf.npages, true);
	if (ret) {
		unpin_buf(&pf->buf);
		return ret;
	}
	mmgrab(current->mm);
	pf->mm = current->mm;
	return pf->buf.npages;
}

static long pin_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct pin_file *pf = file->private_data;
	struct lkdp_buf req;
	struct pinned p;
	long ret;

	switch (cmd) {
	case LKDP_FILL:
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		ret = pin_buf(&p, &req, FOLL_WRITE);
		if (ret)
			return ret;
		memset(p.vaddr, req.value, p.len);
		ret = p.npages;
		unpin_buf(&p);
		return ret;
	case LKDP_REGISTER:
		if (copy_from_user(&req, (void __user *)arg, sizeof(req)))
			return -EFAULT;
		return do_register(pf, &req);
	case LKDP_POKE: {
		guard(mutex)(&pf->lock);
		if (!pf->buf.pages)
			return -ENXIO;
		memset(pf->buf.vaddr, arg, pf->buf.len);
		return 0;
	}
	case LKDP_UNREGISTER: {
		guard(mutex)(&pf->lock);
		if (!pf->buf.pages)
			return -ENXIO;
		unregister_locked(pf);
		return 0;
	}
	default:
		return -ENOTTY;
	}
}

static int pin_open(struct inode *inode, struct file *file)
{
	struct pin_file *pf = kzalloc(sizeof(*pf), GFP_KERNEL);

	if (!pf)
		return -ENOMEM;
	mutex_init(&pf->lock);
	file->private_data = pf;
	return 0;
}

/* the last close, also when the program crashed: nothing may stay pinned */
static int pin_release(struct inode *inode, struct file *file)
{
	struct pin_file *pf = file->private_data;

	scoped_guard(mutex, &pf->lock)
		unregister_locked(pf);
	mutex_destroy(&pf->lock);
	kfree(pf);
	return 0;
}

static const struct file_operations pin_fops = {
	.owner		= THIS_MODULE,
	.open		= pin_open,
	.release	= pin_release,
	.unlocked_ioctl	= pin_ioctl,
};

static struct miscdevice pin_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "lkdpin",
	.fops	= &pin_fops,
	.mode	= 0600,
};
module_misc_device(pin_misc);

MODULE_DESCRIPTION("Pin user pages and write into them");
MODULE_LICENSE("GPL");
