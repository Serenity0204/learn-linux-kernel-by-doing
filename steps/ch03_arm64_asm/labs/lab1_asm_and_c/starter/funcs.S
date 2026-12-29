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
	/* TODO(1): x0 = a, x1 = n; leave the result in x0 */
	mov	x0, #0
	ret
	.size	max_array, . - max_array

/* long sum_map(const long *a, size_t n, long (*f)(long)) */
	.global	sum_map
	.type	sum_map, %function
sum_map:
	/* TODO(2): x0 = a, x1 = n, x2 = f */
	mov	x0, #0
	ret
	.size	sum_map, . - sum_map

/* int walk_frames(unsigned long *lr, int max) */
	.global	walk_frames
	.type	walk_frames, %function
walk_frames:
	/* TODO(3): x0 = lr, w1 = max; x29 is your caller's frame record */
	mov	w0, #0
	ret
	.size	walk_frames, . - walk_frames

	.section .note.GNU-stack, "", %progbits
