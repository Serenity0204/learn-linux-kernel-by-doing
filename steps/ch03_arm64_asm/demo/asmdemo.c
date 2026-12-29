// SPDX-License-Identifier: GPL-2.0
/* Reads a few registers and walks its own stack by hand. */
#define pr_fmt(fmt) "asmdemo: " fmt
#include <linux/module.h>
#include <linux/sched.h>
#include <asm/sysreg.h>

static noinline int asmdemo_inner(int x)
{
	unsigned long *fp = __builtin_frame_address(0);
	int depth;

	/* a frame record is { caller's x29, x30 } */
	for (depth = 0; depth < 3; depth++) {
		pr_info("frame %d: x29 %lx  saved lr %pS\n",
			depth, (unsigned long)fp, (void *)fp[1]);
		fp = (unsigned long *)fp[0];
	}
	dump_stack();
	return x + 1;
}

static noinline int asmdemo_outer(int x)
{
	return asmdemo_inner(x * 2) + 100;
}

static int __init asmdemo_init(void)
{
	unsigned long el = read_sysreg(CurrentEL);
	unsigned long sp_el0 = read_sysreg(sp_el0);

	pr_info("CurrentEL = 0x%lx, so EL%lu\n", el, el >> 2);
	pr_info("sp_el0 = %lx, current = %lx (pid %d, %s)\n",
		sp_el0, (unsigned long)current, current->pid, current->comm);
	pr_info("sp     = %lx, task stack = %lx\n",
		(unsigned long)current_stack_pointer,
		(unsigned long)current->stack);
	pr_info("asmdemo_outer(20) = %d\n", asmdemo_outer(20));
	return 0;
}

static void __exit asmdemo_exit(void)
{
}

module_init(asmdemo_init);
module_exit(asmdemo_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("System registers and frame records");
