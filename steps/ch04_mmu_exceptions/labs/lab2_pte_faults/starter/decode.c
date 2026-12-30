// SPDX-License-Identifier: GPL-2.0
/*
 * Lab 04/2: your file. It is compiled into the test program user/faultlab.c.
 * Bit positions: chapter 04, sections 6 and 11, or the Arm ARM.
 */
#include <sys/mman.h>

#include "decode.h"

/* Step 1 */
static void decode_pte(uint64_t pte, struct pte_bits *b)
{
	/* TODO(1): fill every field */
	*b = (struct pte_bits){};
}

/*
 * Step 2: think first, then run. One private anonymous page, rows in the
 * order of the operations. Replace every -1 with 0 or 1.
 */
static const struct prediction predictions[] = {
	/* write, rdonly, dirty, af, same_frame */
	{ -1, -1, -1, -1, 0 },	/* 0: the page was only read (given: new) */
	{ -1, -1, -1, -1, -1 },	/* 1: then written */
	{ -1, -1, -1, -1, -1 },	/* 2: then mprotect(PROT_READ) */
	{ -1, -1, -1, -1, -1 },	/* 3: then mprotect(PROT_READ | PROT_WRITE) */
	{ -1, -1, -1, -1, -1 },	/* 4: then "1" into /proc/self/clear_refs */
	{ -1, -1, -1, -1, -1 },	/* 5: then read once */
	{ -1, -1, -1, -1, -1 },	/* 6: then fork(): the parent's PTE */
	{ -1, -1, -1, -1, -1 },	/* 7: the child wrote: the child's PTE */
	{ -1, -1, -1, -1, -1 },	/* 8: child gone, the parent writes */
};

/* Step 3 */
static void decode_esr(uint64_t esr, struct esr_info *e)
{
	/* TODO(3): fill every field */
	*e = (struct esr_info){};
}

/*
 * Step 4: inside a signal handler, find ESR_EL1 and FAR_EL1 of the fault.
 * Return 0 on success, -1 if the frame has no ESR record.
 */
static int get_fault_regs(const ucontext_t *uc, uint64_t *esr, uint64_t *far)
{
	/*
	 * TODO(4): uc->uc_mcontext is a struct sigcontext. Its __reserved[]
	 * area is a list of records, each starting with struct _aarch64_ctx
	 * { magic, size }, ended by magic 0. See <asm/sigcontext.h>.
	 */
	return -1;
}

/*
 * Step 5: cause exactly the fault `which` asks for. Set up whatever memory you
 * need; the program around you catches the signal and does not come back.
 */
static void trigger_fault(enum trigger which, char *page)
{
	/* TODO(5) */
}
