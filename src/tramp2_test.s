	.syntax unified
	.thumb
	.text
	.global tramp2
	.thumb_func
tramp2:
	push {r7,lr}
	add r7, sp, #0
	cmp r1, #98
	beq recipe
	cmp r1, #96
	bhi invalid
	ldr r12, 1f
	ldr r12, [r12]
	bx r12
invalid:
	ldr r12, 2f
	ldr r12, [r12]
	bx r12
recipe:
	movs r0, #3
	movs r3, #3
	str r3, [r2]
	pop {r7,pc}
	.align 2
1:	.word g_tbh
2:	.word g_invalid
	.global g_tbh
	.global g_invalid

	.text
	.global entry_patch
	.thumb_func
entry_patch:
	ldr.w ip, 3f
	bx ip
3:	.word 0x11223344
