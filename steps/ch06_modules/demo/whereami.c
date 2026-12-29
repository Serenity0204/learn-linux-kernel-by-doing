// SPDX-License-Identifier: GPL-2.0
/* Where did the kernel put us, and what did it do to our instructions? */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/module.h>

static unsigned int times = 1;
module_param(times, uint, 0644);
MODULE_PARM_DESC(times, "how often to say hello");

static const char greeting[] = "hello";		/* .rodata */
static int counter = 1;				/* .data */
static int zeroed;				/* .bss */
static int only_at_load __initdata = 42;	/* .init.data */

static noinline void say(void)
{
	pr_info("%s, counter=%d zeroed=%d\n", greeting, counter, zeroed);
}

/* Finds the first "bl" (branch with link) in a function and decodes it. */
static void show_first_call(const u32 *code)
{
	int i;

	for (i = 0; i < 32; i++) {
		u32 insn = code[i];
		long imm26;

		if ((insn & 0xfc000000) != 0x94000000)
			continue;
		imm26 = sign_extend32(insn, 25);
		pr_info("say+0x%x: insn %08x, offset %ld bytes, target %pS\n",
			i * 4, insn, imm26 * 4, (const void *)&code[i] + imm26 * 4);
		return;
	}
}

static int __init whereami_init(void)
{
	unsigned int i;

	pr_info("init function  %px (.init.text)\n", whereami_init);
	pr_info("init data      %px (.init.data) = %d\n", &only_at_load, only_at_load);
	pr_info("say()          %px (.text)\n", say);
	pr_info("greeting       %px (.rodata)\n", greeting);
	pr_info("counter        %px (.data)\n", &counter);
	pr_info("zeroed         %px (.bss)\n", &zeroed);
	pr_info("_printk        %px (in the kernel)\n", _printk);
	for (i = 0; i < times; i++)
		say();
	show_first_call((const u32 *)say);
	return 0;
}

static void __exit whereami_exit(void)
{
	pr_info("exit\n");
}

module_init(whereami_init);
module_exit(whereami_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Chapter 06: where a module lives");
