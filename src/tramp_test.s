	.syntax unified
	.thumb
	.text
	.global tramp
	.thumb_func
tramp:
	push {r7,lr}
	add r7, sp, #0
	cmp r1, #98
	bne 1f
	movs r0, #3
	movs r3, #3
	str r3, [r2]
	pop {r7,pc}
1:
	ldr.w r12, 2f
	ldr.w r12, [r12]
	bx r12
	.align 2
2:	.word 0x11223344
