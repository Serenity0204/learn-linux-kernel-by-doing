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

static struct page *pages[LKDR_NPAGES];
static struct lkdr_hdr *hdr;
/* TODO(4): you will need a lock and your own copy of head */
static atomic_t mappings;	/* how many VMAs map the ring right now */

/*
 * TODO(3): count the VMAs that map the ring in "mappings".
 * You need a vm_operations_struct; think about who calls what, and when.
 */

static int ring_mmap(struct file *file, struct vm_area_struct *vma)
{
	/*
	 * TODO(1): map the pages the program asked for, starting at
	 * vma->vm_pgoff, with vm_insert_page().
	 *
	 * TODO(2): refuse what must not work: outside the object, private,
	 * executable (now or later), growing with mremap().
	 */
	return -EINVAL;
}

static long ring_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	/*
	 * TODO(4): LKDR_FILL: write records into free slots, publish head,
	 * return how many. hdr->tail comes from user space.
	 */
	return -ENOTTY;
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
