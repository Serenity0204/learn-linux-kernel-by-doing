/* SPDX-License-Identifier: GPL-2.0 */
/* What the test program expects from decode.c. Do not change this file. */
#ifndef DECODE_H
#define DECODE_H

#include <signal.h>
#include <stdint.h>
#include <ucontext.h>

/* The fields of a level 3 descriptor. Flags are 0 or 1. */
struct pte_bits {
	int valid;	/* does the hardware use this entry? */
	int user;	/* AP[1]: EL0 may access */
	int rdonly;	/* AP[2]: nobody may write */
	int af;		/* access flag */
	int ng;		/* not global: tagged with an ASID */
	int sh;		/* shareability, 0..3 */
	int attrindx;	/* index into MAIR_EL1, 0..7 */
	int write;	/* bit 51: DBM in hardware, "may be written" in Linux */
	int dirty;	/* bit 55: a software bit of Linux */
	int pxn;	/* EL1 may not execute */
	int uxn;	/* EL0 may not execute */
	uint64_t pfn;	/* output address >> 12 */
};

/* One row of the prediction table: the PTE after an operation. 0 or 1. */
struct prediction {
	int write;
	int rdonly;
	int dirty;
	int af;
	int same_frame;	/* the same physical frame as in the row before? */
};

enum fault_type {
	FAULT_OTHER,
	FAULT_TRANSLATION,
	FAULT_ACCESS_FLAG,
	FAULT_PERMISSION,
};

struct esr_info {
	unsigned int ec;	/* exception class */
	unsigned int il;	/* instruction length bit */
	unsigned int iss;	/* instruction specific syndrome */
	enum fault_type type;	/* of an instruction or data abort */
	int level;		/* 0..3, or -1 if type is FAULT_OTHER */
	int wnr;		/* 1 write, 0 read; -1 if not a data abort */
};

/* The faults of step 5. `page` is a written, mapped rw- page. */
enum trigger {
	T_WRITE_READONLY,	/* data abort, permission, level 3, write */
	T_EXEC_NOEXEC,		/* instruction abort, permission, level 3 */
	T_READ_PRESENT_PAGE,	/* data abort, translation, level 3, read, */
				/* on a page that pagemap calls present */
	T_WRITE_NOWHERE,	/* data abort, translation, level 0, write */
	T_READ_LEVEL2,		/* data abort, translation, level 2, read */
	T_READ_KERNEL,		/* read a kernel address */
	T_COUNT,
};

#endif
