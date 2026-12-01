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
	push	{r2, lr}		/* IRQ stack: SPSR_irq, return address */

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
	pop	{r2, lr}
	msr	spsr_cxsf, r2
	bx	lr

	.size irq_run_nested, . - irq_run_nested
