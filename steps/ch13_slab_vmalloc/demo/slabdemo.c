// SPDX-License-Identifier: GPL-2.0
/* Chapter 13 demo: where do slab objects, large kmallocs and vmallocs live? */
#define pr_fmt(fmt) "slabdemo: " fmt
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/mm.h>

static void show_sizes(void)
{
	static const size_t sizes[] = { 1, 100, 130, 4097, 8192, 8193, 100000 };

	for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
		void *p = kmalloc(sizes[i], GFP_KERNEL);

		if (!p)
			return;
		pr_info("kmalloc(%6zu): usable %6zu, from %s\n", sizes[i],
			kmalloc_size_roundup(sizes[i]),
			folio_test_slab(virt_to_folio(p)) ?
			"a slab cache" : "the page allocator");
		kfree(p);
	}
}

static void show_reuse(void)
{
	struct kmem_cache *c;
	void *obj[4] = {}, *again;

	/* SLAB_NO_MERGE: keep it apart even where caches are merged */
	c = kmem_cache_create("slabdemo", 96, 0, SLAB_NO_MERGE, NULL);
	if (!c)
		return;
	for (int i = 0; i < 4; i++) {
		obj[i] = kmem_cache_alloc(c, GFP_KERNEL);
		if (!obj[i])
			goto out;
		pr_info("object %d at %px\n", i, obj[i]);
	}
	kmem_cache_free(c, obj[1]);
	again = kmem_cache_alloc(c, GFP_KERNEL);
	pr_info("freed object 1, allocated again: %px\n", again);
	obj[1] = again;
out:
	for (int i = 0; i < 4; i++)
		if (obj[i])
			kmem_cache_free(c, obj[i]);
	kmem_cache_destroy(c);
}

static void show_vmalloc(void)
{
	void *v[2] = {};

	for (int i = 0; i < 2; i++) {
		v[i] = vmalloc(3 * PAGE_SIZE);
		if (!v[i])
			goto out;
	}
	for (int i = 0; i < 2; i++)
		pr_info("vmalloc(3 pages) at %px: pfn %lx %lx %lx\n", v[i],
			vmalloc_to_pfn(v[i]),
			vmalloc_to_pfn(v[i] + PAGE_SIZE),
			vmalloc_to_pfn(v[i] + 2 * PAGE_SIZE));
out:
	vfree(v[0]);
	vfree(v[1]);
}

static int __init slabdemo_init(void)
{
	show_sizes();
	show_reuse();
	show_vmalloc();
	return 0;
}

static void __exit slabdemo_exit(void)
{
}

module_init(slabdemo_init);
module_exit(slabdemo_exit);
MODULE_DESCRIPTION("Chapter 13 demo");
MODULE_LICENSE("GPL");
