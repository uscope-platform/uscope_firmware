/*
 * gic.h - RPU interrupt controller (Arm PL390 GIC)
 *
 * The RPU has one GIC shared by both R5 cores: one distributor and one CPU
 * interface per core (both at the same address, banked by core). Each core
 * only configures the interrupts it connects and routes them to itself, so
 * the two firmwares never touch each other's interrupts.
 *
 * Handlers run in IRQ mode, with IRQs masked.
 */

#ifndef GIC_H
#define GIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*gic_handler_t)(void *ctx);

/* Lowest (numerically highest) priority that is still let through */
#define GIC_PRIO_DEFAULT    0xA0U

/*
 * Software-generated interrupts: IDs 0-15, raised by one core on another by
 * writing GICD_SGIR. Signalled as IRQ, like everything from the GIC, so never
 * above the FIQ. SGI 0 wakes a core's event loop (EventLoop enables it on
 * every core); taking it does nothing else.
 */
#define GIC_SGI_COUNT       16U
#define GIC_SGI_WAKE        0U

/*
 * Set up this core's CPU interface, enable the distributor and install the
 * GIC dispatcher as the IRQ exception handler. IRQs stay masked in the CPU
 * until irq_enable().
 */
void gic_init(void);

/*
 * Route interrupt `id` to this core with `priority` (0 = highest, multiples
 * of 8) and call `handler(ctx)` when it fires. The interrupt stays disabled
 * until gic_enable(). Returns 0, or -1 if `id` is out of range.
 */
int gic_connect(unsigned int id, gic_handler_t handler, void *ctx, uint8_t priority);

/*
 * Make interrupt `id` edge-triggered (GICD_ICFGR), for a source that only
 * pulses its line. Interrupts are otherwise left at their reset trigger
 * type. Call between gic_connect() and gic_enable().
 */
void gic_set_edge(unsigned int id);

void gic_enable(unsigned int id);
void gic_disable(unsigned int id);

/*
 * Let SGI `id` in on this core, with `priority`. No handler: the dispatcher
 * acknowledges and ends it, and taking it wakes the core from wfe.
 */
void gic_enable_sgi(unsigned int id, uint8_t priority);

/* Raise SGI `id` on core `core` (0: R5_0, 1: R5_1) */
void gic_send_sgi(unsigned int id, unsigned int core);

/* Unmask / mask IRQs in this CPU (CPSR.I) */
static inline void irq_enable(void)
{
    __asm__ volatile("cpsie i" ::: "memory");
}

static inline void irq_disable(void)
{
    __asm__ volatile("cpsid i" ::: "memory");
}

/*
 * From an IRQ handler only: run fn(ctx) with IRQs unmasked, in System mode on
 * the System stack (irq_nested.S), so interrupts of a higher priority than
 * the one being handled can preempt it. Returns with IRQs masked again.
 */
void irq_run_nested(void (*fn)(void *ctx), void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* GIC_H */
