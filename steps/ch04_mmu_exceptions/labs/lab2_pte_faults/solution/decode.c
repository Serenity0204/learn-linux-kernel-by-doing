// SPDX-License-Identifier: GPL-2.0
/* Lab 04/2: decode PTEs and syndromes, then cause faults on purpose. */
#include <sys/mman.h>

#include "decode.h"

#define BIT_AT(x, n) ((int)(((x) >> (n)) & 1))

static void decode_pte(uint64_t pte, struct pte_bits *b)
{
	b->valid = BIT_AT(pte, 0);
	b->attrindx = (pte >> 2) & 7;
	b->user = BIT_AT(pte, 6);
	b->rdonly = BIT_AT(pte, 7);
	b->sh = (pte >> 8) & 3;
	b->af = BIT_AT(pte, 10);
	b->ng = BIT_AT(pte, 11);
	b->pfn = (pte >> 12) & ((1ULL << 36) - 1);	/* bits 47:12 */
	b->write = BIT_AT(pte, 51);
	b->pxn = BIT_AT(pte, 53);
	b->uxn = BIT_AT(pte, 54);
	b->dirty = BIT_AT(pte, 55);
}

static const struct prediction predictions[] = {
	/* write, rdonly, dirty, af, same_frame */
	{ 0, 1, 0, 1, 0 },	/* read only: the zero page */
	{ 1, 0, 1, 1, 0 },	/* written: a new frame */
	{ 0, 1, 1, 1, 1 },	/* PROT_READ keeps the software dirty bit */
	{ 1, 0, 1, 1, 1 },	/* writable again at once: exclusive, dirty */
	{ 1, 0, 1, 0, 1 },	/* clear_refs takes AF away */
	{ 1, 0, 1, 1, 1 },	/* the access flag fault puts it back */
	{ 0, 1, 1, 1, 1 },	/* fork write-protects */
	{ 1, 0, 1, 1, 0 },	/* the child copied */
	{ 1, 0, 1, 1, 1 },	/* the parent reuses its frame */
};

static void decode_esr(uint64_t esr, struct esr_info *e)
{
	unsigned int fsc = esr & 0x3f;
	int data_abort, instruction_abort;

	e->ec = (esr >> 26) & 0x3f;
	e->il = (esr >> 25) & 1;
	e->iss = esr & 0x1ffffff;

	data_abort = e->ec == 0x24 || e->ec == 0x25;
	instruction_abort = e->ec == 0x20 || e->ec == 0x21;

	e->type = FAULT_OTHER;
	e->level = -1;
	if ((data_abort || instruction_abort) && fsc >= 0x04 && fsc <= 0x0f) {
		if (fsc < 0x08)
			e->type = FAULT_TRANSLATION;
		else if (fsc < 0x0c)
			e->type = FAULT_ACCESS_FLAG;
		else
			e->type = FAULT_PERMISSION;
		e->level = fsc & 3;
	}
	e->wnr = data_abort ? (int)((esr >> 6) & 1) : -1;
}

static int get_fault_regs(const ucontext_t *uc, uint64_t *esr, uint64_t *far)
{
	const unsigned char *p = uc->uc_mcontext.__reserved;

	for (;;) {
		const struct _aarch64_ctx *ctx = (const void *)p;

		if (!ctx->magic || !ctx->size)
			return -1;
		if (ctx->magic == ESR_MAGIC) {
			*esr = ((const struct esr_context *)p)->esr;
			*far = uc->uc_mcontext.fault_address;
			return 0;
		}
		p += ctx->size;
	}
}

static void trigger_fault(enum trigger which, char *page)
{
	volatile char *p = page;

	switch (which) {
	case T_WRITE_READONLY:
		mprotect(page, 4096, PROT_READ);
		*p = 1;
		break;
	case T_EXEC_NOEXEC:
		((void (*)(void))page)();
		break;
	case T_READ_PRESENT_PAGE:
		mprotect(page, 4096, PROT_NONE);
		(void)*p;
		break;
	case T_WRITE_NOWHERE:
		/* 512 GiB away: another level 0 entry */
		p[1UL << 39] = 1;
		break;
	case T_READ_LEVEL2:
		/* 2 MiB away: same level 2 table, empty entry */
		(void)p[2UL << 20];
		break;
	case T_READ_KERNEL:
		(void)*(volatile char *)0xffff000000000000UL;
		break;
	default:
		break;
	}
}
