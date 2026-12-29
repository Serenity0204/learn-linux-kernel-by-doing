// SPDX-License-Identifier: GPL-2.0
/*
 * kmalloc, vmalloc and alloc_pages side by side.
 * The report is in /sys/kernel/debug/compare/report.
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt
#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/mm.h>
#include <linux/io.h>
#include <linux/ktime.h>

enum how { BY_KMALLOC, BY_VMALLOC, BY_PAGES, NR_HOW };
static const char * const how_name[] = { "kmalloc", "vmalloc", "alloc_pages" };

/* ---- your part ---- */

/* The physical address behind a kmalloc, page allocator or vmalloc address. */
static phys_addr_t phys_of(const void *addr)
{
	if (is_vmalloc_addr(addr))
		return page_to_phys(vmalloc_to_page(addr)) + offset_in_page(addr);
	return virt_to_phys((void *)addr);
}

/* In how many physically contiguous pieces does [addr, addr + len) lie? */
static int count_runs(const void *addr, size_t len)
{
	phys_addr_t prev = phys_of(addr);
	int runs = 1;

	for (size_t off = PAGE_SIZE; off < len; off += PAGE_SIZE) {
		phys_addr_t now = phys_of(addr + off);

		if (now != prev + PAGE_SIZE)
			runs++;
		prev = now;
	}
	return runs;
}

/* NULL if it cannot be done. No warning in the log when it fails. */
static void *do_alloc(enum how how, size_t size)
{
	switch (how) {
	case BY_KMALLOC:
		return kmalloc(size, GFP_KERNEL | __GFP_NOWARN);
	case BY_VMALLOC:
		return __vmalloc(size, GFP_KERNEL | __GFP_NOWARN);
	default:
		return (void *)__get_free_pages(GFP_KERNEL | __GFP_NOWARN,
						get_order(size));
	}
}

static void do_free(enum how how, void *p, size_t size)
{
	switch (how) {
	case BY_KMALLOC:
		kfree(p);
		break;
	case BY_VMALLOC:
		vfree(p);
		break;
	default:
		free_pages((unsigned long)p, get_order(size));
	}
}

/* How many bytes a request for size really takes. p came from do_alloc(). */
static size_t real_size(enum how how, const void *p, size_t size)
{
	switch (how) {
	case BY_KMALLOC:
		return ksize(p);
	case BY_VMALLOC:
		return PAGE_ALIGN(size);
	default:
		return PAGE_SIZE << get_order(size);
	}
}

/* ---- the measurements (given) ---- */

#define NR_REV	8

/* Pages mapped in reverse order: no two neighbours are contiguous. */
static void show_reversed(struct seq_file *m)
{
	struct page *pages[NR_REV], *first;
	bool phys_ok = true;
	void *v;

	first = alloc_pages(GFP_KERNEL, get_order(NR_REV * PAGE_SIZE));
	if (!first)
		return;
	split_page(first, get_order(NR_REV * PAGE_SIZE));
	for (int i = 0; i < NR_REV; i++)
		pages[i] = first + NR_REV - 1 - i;
	v = vmap(pages, NR_REV, VM_MAP, PAGE_KERNEL);
	if (v) {
		for (int i = 0; i < NR_REV; i++)
			phys_ok &= phys_of(v + i * PAGE_SIZE + 5) ==
				   page_to_phys(pages[i]) + 5;
		seq_printf(m, "reversed phys_ok %d runs %d\n", phys_ok,
			   count_runs(v, NR_REV * PAGE_SIZE));
		vunmap(v);
	}
	for (int i = 0; i < NR_REV; i++)
		__free_page(pages[i]);
}

static void show_runs(struct seq_file *m)
{
	for (enum how how = 0; how < NR_HOW; how++) {
		size_t len = 16 * PAGE_SIZE;
		void *p = do_alloc(how, len);
		phys_addr_t phys;

		if (!p)
			continue;
		phys = phys_of(p);
		seq_printf(m, "runs %s %d (virt %px phys %pa)\n",
			   how_name[how], count_runs(p, len), p, &phys);
		do_free(how, p, len);
	}
	show_reversed(m);
}

static void show_sizes(struct seq_file *m)
{
	static const size_t sizes[] = { 100, 5000, 20000, 100000 };

	for (enum how how = 0; how < NR_HOW; how++) {
		size_t max = 0;

		seq_printf(m, "real %s", how_name[how]);
		for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
			void *p = do_alloc(how, sizes[i]);

			seq_printf(m, " %zu",
				   p ? real_size(how, p, sizes[i]) : 0);
			if (p)
				do_free(how, p, sizes[i]);
		}
		/* double the size until it fails, but stop at 32 MiB */
		for (size_t size = PAGE_SIZE; size <= SZ_32M; size *= 2) {
			void *p = do_alloc(how, size);

			if (!p)
				break;
			max = size;
			do_free(how, p, size);
		}
		seq_printf(m, " max_KiB %zu\n", max / 1024);
	}
}

#define ROUNDS	200

static void show_cost(struct seq_file *m)
{
	static const size_t sizes[] = { 64, 4096, 65536 };

	for (int i = 0; i < ARRAY_SIZE(sizes); i++) {
		seq_printf(m, "ns %zu", sizes[i]);
		for (enum how how = 0; how < NR_HOW; how++) {
			u64 t = 0;
			int n;

			/* the first tenth is a warm-up and is not timed */
			for (n = -ROUNDS / 10; n < ROUNDS; n++) {
				void *p;

				if (!n)
					t = ktime_get_ns();
				p = do_alloc(how, sizes[i]);
				if (!p)
					break;
				do_free(how, p, sizes[i]);
			}
			t = ktime_get_ns() - t;
			seq_printf(m, " %s %llu", how_name[how],
				   n == ROUNDS ? div_u64(t, ROUNDS) : 0);
			cond_resched();
		}
		seq_putc(m, '\n');
	}
}

static int report_show(struct seq_file *m, void *unused)
{
	show_runs(m);
	show_sizes(m);
	show_cost(m);
	return 0;
}
DEFINE_SHOW_ATTRIBUTE(report);

static struct dentry *dir;

static int __init compare_init(void)
{
	dir = debugfs_create_dir("compare", NULL);
	debugfs_create_file("report", 0400, dir, NULL, &report_fops);
	return 0;
}

static void __exit compare_exit(void)
{
	debugfs_remove(dir);
}

module_init(compare_init);
module_exit(compare_exit);
MODULE_DESCRIPTION("Chapter 13 lab: kmalloc, vmalloc and alloc_pages");
MODULE_LICENSE("GPL");
