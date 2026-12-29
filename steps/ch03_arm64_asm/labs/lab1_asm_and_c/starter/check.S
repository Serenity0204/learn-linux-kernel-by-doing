/* SPDX-License-Identifier: GPL-2.0 */
/* Given to you: helpers of the test. Worth reading after step 2. */
	.text

/*
 * unsigned long check_call(long a0, long a1, long a2, void *fn, long *ret)
 *
 * Calls fn(a0, a1, a2) with known values in x19-x28 and stores its result
 * in *ret. Returns a bit mask of what fn did not preserve:
 * bits 0-9 are x19-x28, bit 10 is x29, bit 11 is sp.
 */
	.macro	expect reg, bit, value
	ldr	x10, =\value
	cmp	\reg, x10
	cset	x10, ne
	orr	x0, x0, x10, lsl #\bit
	.endm

	.global	check_call
	.global	check_call_return
	.type	check_call, %function
check_call:
	stp	x29, x30, [sp, #-112]!	/* push a frame record */
	mov	x29, sp
	stp	x19, x20, [sp, #16]
	stp	x21, x22, [sp, #32]
	stp	x23, x24, [sp, #48]
	stp	x25, x26, [sp, #64]
	stp	x27, x28, [sp, #80]
	str	x4, [sp, #96]		/* where the result goes */
	adrp	x10, check_call_fp
	mov	x11, sp
	str	x11, [x10, #:lo12:check_call_fp]
	mov	x9, x3
	ldr	x19, =0x1919191919191919
	ldr	x20, =0x2020202020202020
	ldr	x21, =0x2121212121212121
	ldr	x22, =0x2222222222222222
	ldr	x23, =0x2323232323232323
	ldr	x24, =0x2424242424242424
	ldr	x25, =0x2525252525252525
	ldr	x26, =0x2626262626262626
	ldr	x27, =0x2727272727272727
	ldr	x28, =0x2828282828282828
	blr	x9
check_call_return:
	mov	x1, x0			/* the result of fn */
	mov	x0, #0			/* the mask */
	expect	x19, 0, 0x1919191919191919
	expect	x20, 1, 0x2020202020202020
	expect	x21, 2, 0x2121212121212121
	expect	x22, 3, 0x2222222222222222
	expect	x23, 4, 0x2323232323232323
	expect	x24, 5, 0x2424242424242424
	expect	x25, 6, 0x2525252525252525
	expect	x26, 7, 0x2626262626262626
	expect	x27, 8, 0x2727272727272727
	expect	x28, 9, 0x2828282828282828
	adrp	x10, check_call_fp
	ldr	x11, [x10, #:lo12:check_call_fp]
	cmp	x29, x11
	cset	x10, ne
	orr	x0, x0, x10, lsl #10
	mov	x12, sp
	cmp	x12, x11
	cset	x10, ne
	orr	x0, x0, x10, lsl #11
	mov	sp, x11			/* repair both before using them */
	mov	x29, x11
	ldr	x10, [sp, #96]
	str	x1, [x10]
	ldp	x19, x20, [sp, #16]
	ldp	x21, x22, [sp, #32]
	ldp	x23, x24, [sp, #48]
	ldp	x25, x26, [sp, #64]
	ldp	x27, x28, [sp, #80]
	ldp	x29, x30, [sp], #112
	ret
	.size	check_call, . - check_call

/* int walk_from(unsigned long *lr, int max, void *fp): walk_frames with x29 = fp */
	.global	walk_from
	.type	walk_from, %function
walk_from:
	stp	x29, x30, [sp, #-16]!
	mov	x29, x2
	bl	walk_frames
	ldp	x29, x30, [sp], #16
	ret
	.size	walk_from, . - walk_from

	.bss
	.balign	8
	.global	check_call_fp
check_call_fp:
	.skip	8
	.section .note.GNU-stack, "", %progbits
