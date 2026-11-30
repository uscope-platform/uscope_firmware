/*
 * fiq.h - the core's FIQ, for an interrupt straight from the PL
 *
 * Vivado's "RPU legacy" interrupts wire a PL signal to an R5 core's own nFIQ
 * pin: nfiq0_lpd_rpu to R5_0, nfiq1_lpd_rpu to R5_1. It bypasses both GICs,
 * so Linux never sees it. Active low and level-sensitive: the PL holds it low
 * until the handler has serviced the source, usually by writing a register
 * of the PL design (LPD-PL, 0x80000000 up, mapped by the MPU).
 *
 * The GIC signals everything as IRQ (GICC_CTLR.FIQEn is 0), so FIQ carries
 * only this. FIQ pre-empts IRQ handlers and the background: the handler must
 * not touch what they share (no printf, no IPI, nothing the event loop
 * uses) unless both sides mask FIQ around it. It runs in FIQ mode, on the
 * 1 KiB FIQ stack, with IRQ and FIQ masked; the entry code saves the FPU
 * registers, so it may use floating point.
 */

#ifndef FIQ_H
#define FIQ_H

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*fiq_handler_t)(void *ctx);

/*
 * Call handler(ctx) on every FIQ, replacing the default (panic: unexpected
 * exception). Does not unmask FIQ.
 */
void fiq_connect(fiq_handler_t handler, void *ctx);

/* Unmask / mask FIQ in this CPU (CPSR.F). Masked from reset. */
static inline void fiq_enable(void)
{
    __asm__ volatile("cpsie f" ::: "memory");
}

static inline void fiq_disable(void)
{
    __asm__ volatile("cpsid f" ::: "memory");
}

#ifdef __cplusplus
}
#endif

#endif /* FIQ_H */
