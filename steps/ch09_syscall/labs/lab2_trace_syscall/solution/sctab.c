// SPDX-License-Identifier: GPL-2.0
/*
 * Looks at the system call table without touching it: can the kernel write
 * to this address? The CPU is asked with the instruction "at s1e1w".
 * For learning only.
 */
#include <linux/init.h>
#include <linux/irqflags.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/unistd.h>
#include <asm/barrier.h>
#include <asm/sysreg.h>

static unsigned long table;
module_param(table, ulong, 0400);
MODULE_PARM_DESC(table, "address of sys_call_table, from /proc/kallsyms");

static int some_variable;
static const int some_constant = 1;

/* 1 if a store from the kernel to addr would be allowed, 0 if it would fault. */
static int kernel_can_write(const void *addr)
{
	unsigned long flags;
	u64 par;

	local_irq_save(flags);		/* an interrupt could overwrite PAR_EL1 */
	asm volatile("at s1e1w, %0" : : "r" (addr));
	isb();
	par = read_sysreg(par_el1);
	local_irq_restore(flags);

	return !(par & 1);		/* bit 0: the translation failed */
}

static int __init sctab_init(void)
{
	void * const *entry;

	if (!table) {
		pr_err("sctab: give table=0x... (see /proc/kallsyms)\n");
		return -EINVAL;
	}
	entry = (void * const *)table + __NR_openat;
	pr_info("sctab: entry %d is %ps\n", __NR_openat, *entry);
	pr_info("sctab: writable: table=%d variable=%d constant=%d\n",
		kernel_can_write(entry), kernel_can_write(&some_variable),
		kernel_can_write(&some_constant));
	return 0;
}

static void __exit sctab_exit(void)
{
}

module_init(sctab_init);
module_exit(sctab_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("is the system call table writable?");
