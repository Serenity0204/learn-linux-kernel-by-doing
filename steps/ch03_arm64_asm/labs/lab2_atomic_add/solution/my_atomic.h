/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Your file. Write every operation with inline assembly; do not call the
 * kernel's atomic functions or the compiler's __atomic builtins.
 */
#ifndef MY_ATOMIC_H
#define MY_ATOMIC_H

#include <linux/atomic.h>
#include <linux/types.h>
#include <asm/sysreg.h>

/* Step 1: *v += i with ldr, add, str. Returns the old value. Not atomic. */
static __always_inline int plain_fetch_add(int i, int *v)
{
	int old, new;

	asm volatile(
	"	ldr	%w[old], %[v]\n"
	"	add	%w[new], %w[old], %w[i]\n"
	"	str	%w[new], %[v]\n"
	: [old] "=&r" (old), [new] "=&r" (new), [v] "+m" (*v)
	: [i] "r" (i));

	return old;
}

/* Step 2: the same, atomic, with ldxr and stxr. Returns the old value. */
static __always_inline int llsc_fetch_add(int i, int *v)
{
	int old, new;
	unsigned int failed;

	asm volatile(
	"1:	ldxr	%w[old], %[v]\n"
	"	add	%w[new], %w[old], %w[i]\n"
	"	stxr	%w[failed], %w[new], %[v]\n"
	"	cbnz	%w[failed], 1b\n"
	: [old] "=&r" (old), [new] "=&r" (new), [failed] "=&r" (failed),
	  [v] "+Q" (*v)
	: [i] "r" (i));

	return old;
}

/* Step 3: does this CPU have the LSE atomic instructions? */
static __always_inline bool cpu_has_lse(void)
{
	u64 isar0 = read_sysreg(id_aa64isar0_el1);

	return ((isar0 >> 20) & 0xf) >= 2;
}

/* Step 3: the same as step 2, with one ldadd. Called only if cpu_has_lse(). */
static __always_inline int lse_fetch_add(int i, int *v)
{
	int old;

	asm volatile(
	"	.arch_extension lse\n"
	"	ldadd	%w[i], %w[old], %[v]\n"
	: [old] "=r" (old), [v] "+Q" (*v)
	: [i] "r" (i));

	return old;
}

/*
 * Step 4: add i to the counter of an atomic_t, returning nothing. Use LSE if
 * the CPU has it, LL/SC otherwise. Others update v with the kernel's
 * atomic_add() at the same time, and nothing may get lost.
 */
static __always_inline void my_add(int i, atomic_t *v)
{
	if (cpu_has_lse())
		lse_fetch_add(i, &v->counter);
	else
		llsc_fetch_add(i, &v->counter);
}

#endif
