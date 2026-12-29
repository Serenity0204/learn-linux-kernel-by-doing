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
	/* TODO(1) */
	return 0;
}

/* Step 2: the same, atomic, with ldxr and stxr. Returns the old value. */
static __always_inline int llsc_fetch_add(int i, int *v)
{
	/* TODO(2) */
	return 0;
}

/* Step 3: does this CPU have the LSE atomic instructions? */
static __always_inline bool cpu_has_lse(void)
{
	/* TODO(3): ID_AA64ISAR0_EL1, field Atomic, bits 23:20 */
	return false;
}

/* Step 3: the same as step 2, with one ldadd. Called only if cpu_has_lse(). */
static __always_inline int lse_fetch_add(int i, int *v)
{
	/* TODO(3) */
	return 0;
}

/*
 * Step 4: add i to the counter of an atomic_t, returning nothing. Use LSE if
 * the CPU has it, LL/SC otherwise. Others update v with the kernel's
 * atomic_add() at the same time, and nothing may get lost.
 */
static __always_inline void my_add(int i, atomic_t *v)
{
	/* TODO(4) */
}

#endif
