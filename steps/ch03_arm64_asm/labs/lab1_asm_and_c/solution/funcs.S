/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Your file. The C prototypes are in lab.h. AAPCS64 in short:
 * arguments in x0-x7, result in x0, x19-x28 and x29 and sp must come
 * back unchanged, sp is a multiple of 16, x30 holds the return address.
 */
	.text

/* long max_array(const long *a, size_t n) */
	.global	max_array
	.type	max_array, %function
max_array:
	mov	x2, x0			/* x2 walks the array */
	mov	x0, #0x8000000000000000	/* LONG_MIN: the best so far */
	cbz	x1, 2f
1:	ldr	x3, [x2], #8		/* x3 = *x2++ */
	cmp	x3, x0
	csel	x0, x3, x0, gt		/* signed greater than */
	subs	x1, x1, #1
	b.ne	1b
2:	ret
	.size	max_array, . - max_array

/* long sum_map(const long *a, size_t n, long (*f)(long)) */
	.global	sum_map
	.type	sum_map, %function
sum_map:
	stp	x29, x30, [sp, #-48]!	/* frame record at the bottom */
	mov	x29, sp
	stp	x19, x20, [sp, #16]
	stp	x21, x22, [sp, #32]
	mov	x19, x0			/* what must survive blr goes to */
	mov	x20, x1			/* callee-saved registers */
	mov	x21, x2
	mov	x22, #0			/* the sum */
	cbz	x20, 2f
1:	ldr	x0, [x19], #8
	blr	x21
	add	x22, x22, x0
	subs	x20, x20, #1
	b.ne	1b
2:	mov	x0, x22
	ldp	x19, x20, [sp, #16]
	ldp	x21, x22, [sp, #32]
	ldp	x29, x30, [sp], #48
	ret
	.size	sum_map, . - sum_map

/* int walk_frames(unsigned long *lr, int max) */
	.global	walk_frames
	.type	walk_frames, %function
walk_frames:
	mov	w2, #0			/* entries stored */
	mov	x3, x29			/* current frame record */
1:	cbz	x3, 2f
	cmp	w2, w1
	b.ge	2f
	ldp	x3, x4, [x3]		/* x3 = next record, x4 = saved x30 */
	str	x4, [x0, w2, sxtw #3]	/* lr[w2] = x4 */
	add	w2, w2, #1
	b	1b
2:	mov	w0, w2
	ret
	.size	walk_frames, . - walk_frames

	.section .note.GNU-stack, "", %progbits
