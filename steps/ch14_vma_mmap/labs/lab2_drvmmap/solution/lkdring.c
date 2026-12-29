// SPDX-License-Identifier: GPL-2.0
/*
 * lkdring: /dev/lkdring shares a ring of records with user space through mmap().
 * The kernel produces (ioctl LKDR_FILL), the program consumes without syscalls.
 */
#include <linux/atomic.h>
#include <linux/fs.h>
#include <linux/gfp.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>

#include "ring.h"

#define PER_PAGE	(PAGE_SIZE / sizeof(struct lkdr_rec))

static struct page *pages[LKDR_NPAGES];
static struct lkdr_hdr *hdr;
static DEFINE_MUTEX(fill_lock);
static u32 head;		/* the kernel's own copy; hdr->head is only published */
static atomic_t mappings;	/* how many VMAs map the ring right now */

static struct lkdr_rec *slot(u32 i)
{
	i %= LKDR_NSLOTS;
	return (struct lkdr_rec *)page_address(pages[1 + i / PER_PAGE]) + i % PER_PAGE;
}

static void ring_vm_open(struct vm_area_struct *vma)
{
	atomic_inc(&mappings);
}

static void ring_vm_close(struct vm_area_struct *vma)
{
	atomic_dec(&mappings);
}

static const struct vm_operations_struct ring_vm_ops = {
	.open	= ring_vm_open,
	.close	= ring_vm_close,
};

static int ring_mmap(struct file *file, struct vm_area_struct *vma)
{
	unsigned long n = vma_pages(vma);
	unsigned long i;
	int ret;

	/* the request must lie inside the object; written so it cannot overflow */
	if (vma->vm_pgoff >= LKDR_NPAGES || n > LKDR_NPAGES - vma->vm_pgoff)
		return -EINVAL;
	/*
	 * A private mapping would get a copy on the first write. Test MAYSHARE:
	 * a MAP_SHARED mapping of a read-only fd has no VM_SHARED.
	 */
	if (!(vma->vm_flags & VM_MAYSHARE))
		return -EINVAL;
	if (vma->vm_flags & VM_EXEC)
		return -EPERM;
	/* ... and no mprotect(PROT_EXEC) later */
	vm_flags_clear(vma, VM_MAYEXEC);
	/* mremap() must not grow it, and core dumps skip it */
	vm_flags_set(vma, VM_DONTEXPAND | VM_DONTDUMP);

	for (i = 0; i < n; i++) {
		ret = vm_insert_page(vma, vma->vm_start + i * PAGE_SIZE,
				     pages[vma->vm_pgoff + i]);
		if (ret)
			return ret;	/* the core removes what was inserted */
	}

	vma->vm_ops = &ring_vm_ops;
	ring_vm_open(vma);		/* mmap() itself does not call ->open() */
	return 0;
}

static long ring_fill(void)
{
	long done = 0;
	u32 tail;

	guard(mutex)(&fill_lock);

	/* pairs with the consumer's release: it has finished reading the slot */
	tail = smp_load_acquire(&hdr->tail);
	/* user space can write anything here: check before believing it */
	if (head - tail > LKDR_NSLOTS)
		return -EINVAL;

	while (head - tail < LKDR_NSLOTS) {
		struct lkdr_rec *r = slot(head);

		r->seq = head;
		r->square = head * head;
		snprintf(r->text, sizeof(r->text), "record %u", head);
		head++;
		done++;
	}
	/* the records must be visible before the new head */
	smp_store_release(&hdr->head, head);
	return done;
}

static long ring_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	if (cmd != LKDR_FILL)
		return -ENOTTY;
	return ring_fill();
}

static const struct file_operations ring_fops = {
	.owner		= THIS_MODULE,
	.mmap		= ring_mmap,
	.unlocked_ioctl	= ring_ioctl,
};

/* /sys/class/misc/lkdring/mappings */
static ssize_t mappings_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	return sysfs_emit(buf, "%d\n", atomic_read(&mappings));
}
static DEVICE_ATTR_RO(mappings);

static struct attribute *ring_attrs[] = {
	&dev_attr_mappings.attr,
	NULL
};
ATTRIBUTE_GROUPS(ring);

static struct miscdevice ring_misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= "lkdring",
	.fops	= &ring_fops,
	.groups	= ring_groups,
	.mode	= 0600,
};

static void free_pages_array(void)
{
	int i;

	for (i = 0; i < LKDR_NPAGES; i++)
		if (pages[i])
			__free_page(pages[i]);
}

static int __init ring_init(void)
{
	int i, ret;

	BUILD_BUG_ON(sizeof(struct lkdr_rec) != 64);
	BUILD_BUG_ON(LKDR_NSLOTS > (LKDR_NPAGES - 1) * PAGE_SIZE / 64);

	for (i = 0; i < LKDR_NPAGES; i++) {
		/* zeroed: user space will see every byte of these pages */
		pages[i] = alloc_page(GFP_KERNEL | __GFP_ZERO);
		if (!pages[i]) {
			ret = -ENOMEM;
			goto err;
		}
	}
	hdr = page_address(pages[0]);
	hdr->nslots = LKDR_NSLOTS;
	hdr->slot_size = sizeof(struct lkdr_rec);

	ret = misc_register(&ring_misc);
	if (ret)
		goto err;
	return 0;
err:
	free_pages_array();
	return ret;
}

static void __exit ring_exit(void)
{
	/* a mapping holds the file open, so nothing is mapped any more */
	misc_deregister(&ring_misc);
	free_pages_array();
}

module_init(ring_init);
module_exit(ring_exit);

MODULE_DESCRIPTION("A ring shared with user space through mmap");
MODULE_LICENSE("GPL");
