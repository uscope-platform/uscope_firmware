/*
 * irq_nested.S - run part of an IRQ handler with IRQs unmasked
 *
 * void irq_run_nested(void (*fn)(void *), void *ctx)
 *
 * Called from an IRQ handler (IRQ mode, IRQs masked). Runs fn(ctx) in System
 * mode with IRQs unmasked, so the GIC can signal interrupts of a higher
 * priority than the one being handled, then returns to the handler in IRQ
 * mode with IRQs masked again.
 *
 * Why System mode: taking an IRQ overwrites LR_irq and SPSR_irq. In IRQ mode
 * a nested IRQ would destroy fn's own lr and the handler's SPSR_irq. In
 * System mode fn's lr is LR_sys, which the nested IRQ leaves alone; SPSR_irq
 * is saved here, on the IRQ stack, before IRQs are unmasked.
 *
 * fn runs on the System stack, below the interrupted background's frame:
 * the interrupted code's sp and lr are System mode's too, so both are saved
 * and restored around fn. Everything else the interrupted code had live is
 * already saved: r0-r3, r12 and d0-d7 by IRQHandler, r4-r11 and d8-d15 by
 * fn (AAPCS callee-saved).
 *
 * irq_nest_top: while fn runs, the IRQ mode sp a nested IRQ starts from, so
 * the nested IRQHandler's frame (r0-r3, r12, lr) sits right below it; 0 when
 * nothing is nested, and the frame is at the top of the IRQ stack.
 * panic_interrupted() reads the interrupted pc from that frame.
 */

	.syntax unified
	.arm

	.section .tcm_text, "ax"
	.global irq_run_nested
	.type irq_run_nested, %function
	.balign 4
irq_run_nested:
	/* IRQ mode, IRQs masked. r0 = fn, r1 = ctx */
	mrs	r2, spsr
	ldr	r3, =irq_nest_top
	ldr	r12, [r3]
	push	{r2, r3, r12, lr}	/* IRQ stack: SPSR_irq, &irq_nest_top, its
					   value (an outer nesting's), return address */
	str	sp, [r3]		/* a nested IRQ's frame goes right below */

	cps	#0x1f			/* System mode; IRQs still masked */
	mov	r2, sp
	bic	sp, sp, #7		/* AAPCS: sp 8-byte aligned at a call */
	push	{r2, lr}		/* interrupted code's sp (unaligned) and lr */

	mov	r2, r0
	mov	r0, r1
	cpsie	i
	blx	r2			/* fn(ctx) */
	cpsid	i

	pop	{r2, lr}
	mov	sp, r2

	cps	#0x12			/* IRQ mode */
	pop	{r2, r3, r12, lr}
	str	r12, [r3]		/* irq_nest_top back to the outer value */
	msr	spsr_cxsf, r2
	bx	lr

	.size irq_run_nested, . - irq_run_nested

	.ltorg

	.bss
	.global irq_nest_top
	.type irq_nest_top, %object
	.balign 4
irq_nest_top:
	.space 4
	.size irq_nest_top, 4
