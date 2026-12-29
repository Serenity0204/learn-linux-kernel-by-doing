// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 15/2: a buffer whose pages appear only when user space touches them,
 * and which knows which pages were written.
 */
#include <linux/fs.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/pagemap.h>
#include <linux/uaccess.h>

#include "lazybuf.h"

static unsigned int max_pages = LAZY_PAGES;
module_param(max_pages, uint, 0644);
MODULE_PARM_DESC(max_pages, "how many pages may be allocated");

static DEFINE_MUTEX(lazy_lock);		/* protects pages[] and allocated */
static struct page *pages[LAZY_PAGES];
static unsigned int allocated;
static atomic_t faults = ATOMIC_INIT(0);
static DECLARE_BITMAP(dirty, LAZY_PAGES);

static vm_fault_t lazy_fault(struct vm_fault *vmf)
{
	vm_fault_t ret = 0;
	struct page *page;

	atomic_inc(&faults);

	/* vmf->pgoff counts pages from the start of the device */
	if (vmf->pgoff >= LAZY_PAGES)
		return VM_FAULT_SIGBUS;

	mutex_lock(&lazy_lock);
	page = pages[vmf->pgoff];
	if (!page) {
		if (allocated >= max_pages) {
			ret = VM_FAULT_SIGBUS;
			goto out;
		}
		page = alloc_page(GFP_HIGHUSER | __GFP_ZERO);
		if (!page) {
			ret = VM_FAULT_OOM;
			goto out;
		}
		pages[vmf->pgoff] = page;
		allocated++;
	}
	/* the reference of the new mapping; the core drops it on unmap */
	get_page(page);
	vmf->page = page;
out:
	mutex_unlock(&lazy_lock);
	return ret;
}

/* Called before a page of a shared mapping becomes writable. */
static vm_fault_t lazy_page_mkwrite(struct vm_fault *vmf)
{
	/*
	 * Our pages have no ->mapping, so we must lock the page ourselves and
	 * say so. The core keeps it locked until the PTE is writable.
	 */
	lock_page(vmf->page);
	set_bit(vmf->pgoff, dirty);
	return VM_FAULT_LOCKED;
}

static const struct vm_operations_struct lazy_vm_ops = {
	.fault = lazy_fault,
	.page_mkwrite = lazy_page_mkwrite,
};

static int lazy_mmap(struct file *file, struct vm_area_struct *vma)
{
	/* a private mapping would write to copies we never hear of */
	if (!(vma->vm_flags & VM_MAYSHARE))
		return -EINVAL;
	vma->vm_ops = &lazy_vm_ops;
	return 0;
}

/*
 * Given: removes the PTEs of page i from every mapping. The caller must hold
 * the page lock. The test relies on the message below.
 */
static void lazy_unmap_page(struct address_space *mapping, struct page *page,
			    int i)
{
	WARN_ONCE(!PageLocked(page), "lazybuf: unmap without the page lock\n");
	unmap_mapping_range(mapping, (loff_t)i << PAGE_SHIFT, PAGE_SIZE, 1);
}

static u64 lazy_collect(struct address_space *mapping)
{
	struct page *page;
	u64 bits = 0;
	int i;

	for (i = 0; i < LAZY_PAGES; i++) {
		mutex_lock(&lazy_lock);
		page = pages[i];
		mutex_unlock(&lazy_lock);
		if (!page)
			continue;

		/* no writer can finish a write fault while we hold this */
		lock_page(page);
		if (test_and_clear_bit(i, dirty)) {
			bits |= BIT_ULL(i);
			/* remove the PTEs: the next write faults again */
			lazy_unmap_page(mapping, page, i);
		}
		unlock_page(page);
	}
	return bits;
}

static long lazy_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	void __user *uarg = (void __user *)arg;
	struct lazy_stat st;
	u64 bits;

	switch (cmd) {
	case LAZY_STAT:
		mutex_lock(&lazy_lock);
		st.allocated = allocated;
		mutex_unlock(&lazy_lock);
		st.faults = atomic_read(&faults);
		/* not under lazy_lock: copy_to_user() may fault */
		return copy_to_user(uarg, &st, sizeof(st)) ? -EFAULT : 0;
	case LAZY_COLLECT:
		bits = lazy_collect(file->f_mapping);
		return copy_to_user(uarg, &bits, sizeof(bits)) ? -EFAULT : 0;
	default:
		return -ENOTTY;
	}
}

static const struct file_operations lazy_fops = {
	.owner = THIS_MODULE,
	.mmap = lazy_mmap,
	.unlocked_ioctl = lazy_ioctl,
};

static struct miscdevice lazy_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "lazybuf",
	.fops = &lazy_fops,
};

static int __init lazy_init(void)
{
	return misc_register(&lazy_dev);
}

static void __exit lazy_exit(void)
{
	int i;

	misc_deregister(&lazy_dev);
	/* no file is open and so no mapping is left */
	for (i = 0; i < LAZY_PAGES; i++)
		if (pages[i])
			__free_page(pages[i]);
}

module_init(lazy_init);
module_exit(lazy_exit);
MODULE_DESCRIPTION("lab 15/2: pages on demand and dirty tracking");
MODULE_LICENSE("GPL");
