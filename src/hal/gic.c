/*
 * gic.c - RPU interrupt controller (Arm PL390 GIC)
 */

#include <stddef.h>

#include "gic.h"
#include "xil_exception.h"

#define REG32(addr)         (*(volatile uint32_t *)(addr))
#define REG8(addr)          (*(volatile uint8_t *)(addr))

#define GICD_BASE           0xF9000000U     /* distributor, shared by both cores */
#define GICC_BASE           0xF9001000U     /* CPU interface, banked per core */

#define GICD_CTLR           REG32(GICD_BASE + 0x000)
#define GICD_TYPER          REG32(GICD_BASE + 0x004)
#define GICD_ISENABLER(n)   REG32(GICD_BASE + 0x100 + 4 * (n))
#define GICD_ICENABLER(n)   REG32(GICD_BASE + 0x180 + 4 * (n))
#define GICD_ICPENDR(n)     REG32(GICD_BASE + 0x280 + 4 * (n))
#define GICD_ISACTIVER(n)   REG32(GICD_BASE + 0x300 + 4 * (n))
#define GICD_IPRIORITYR(id) REG8(GICD_BASE + 0x400 + (id))
#define GICD_ITARGETSR(id)  REG8(GICD_BASE + 0x800 + (id))
#define GICD_ICFGR(n)       REG32(GICD_BASE + 0xC00 + 4 * (n))
#define GICD_SGIR           REG32(GICD_BASE + 0xF00)

#define GICC_CTLR           REG32(GICC_BASE + 0x00)
#define GICC_PMR            REG32(GICC_BASE + 0x04)
#define GICC_IAR            REG32(GICC_BASE + 0x0C)
#define GICC_EOIR           REG32(GICC_BASE + 0x10)

#define GIC_SPURIOUS        1020U           /* IAR IDs from here up mean "nothing" */
#define GIC_MAX_IRQS        256U            /* table size; the real count is in TYPER */

struct gic_vector {
    gic_handler_t handler;
    void *ctx;
};

static struct gic_vector vectors[GIC_MAX_IRQS];
static unsigned int n_irqs;

static void gic_dispatch(void *unused)
{
    (void)unused;

    /* Serve everything pending for this core before returning */
    for (;;) {
        uint32_t iar = GICC_IAR;
        unsigned int id = iar & 0x3FFU;

        if (id >= GIC_SPURIOUS)
            break;
        if (id < GIC_MAX_IRQS && vectors[id].handler)
            vectors[id].handler(vectors[id].ctx);
        GICC_EOIR = iar;
    }
}

/*
 * End the interrupts a previous run of this core left active. A panic inside
 * an interrupt handler never reaches GICC_EOIR, and restarting the core does
 * not reset the GIC: the interrupt stays active, and this CPU interface's
 * running priority stays at its priority, so the GIC signals nothing at that
 * priority or below, ever again. End them highest priority first: the
 * reverse of the order nested handlers acknowledged them in.
 */
static void gic_end_stale(void)
{
    for (unsigned int n = 0; n < n_irqs; n++) {
        unsigned int stale = 0;
        uint8_t stale_prio = 0xFFU;

        for (unsigned int id = 32U; id < n_irqs; id++) {
            if (!(GICD_ISACTIVER(id / 32U) & (1U << (id % 32U))) ||
                !(GICD_ITARGETSR(id) & (1U << R5_CORE)))
                continue;
            if (stale == 0 || GICD_IPRIORITYR(id) < stale_prio) {
                stale = id;
                stale_prio = GICD_IPRIORITYR(id);
            }
        }
        if (stale == 0)
            return;
        GICC_EOIR = stale;
    }
}

void gic_init(void)
{
    n_irqs = ((GICD_TYPER & 0x1FU) + 1U) * 32U;
    if (n_irqs > GIC_MAX_IRQS)
        n_irqs = GIC_MAX_IRQS;

    /*
     * The distributor is shared: just make sure it is on. Writing 1 again is
     * harmless if the other core already enabled it.
     */
    GICD_CTLR = 1U;

    GICC_PMR = 0xF0U;           /* let priorities 0x00..0xE8 through */
    GICC_CTLR = 1U;
    gic_end_stale();

    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_IRQ_INT, gic_dispatch, NULL);
}

int gic_connect(unsigned int id, gic_handler_t handler, void *ctx, uint8_t priority)
{
    if (id >= n_irqs || id < 32U)   /* SPIs only: SGIs/PPIs are not routed */
        return -1;

    gic_disable(id);
    vectors[id].handler = handler;
    vectors[id].ctx = ctx;

    GICD_IPRIORITYR(id) = priority;
    GICD_ITARGETSR(id) = 1U << R5_CORE;                 /* this core only */
    GICD_ICPENDR(id / 32U) = 1U << (id % 32U);          /* drop a stale edge */
    return 0;
}

void gic_enable(unsigned int id)
{
    GICD_ISENABLER(id / 32U) = 1U << (id % 32U);
}

void gic_disable(unsigned int id)
{
    GICD_ICENABLER(id / 32U) = 1U << (id % 32U);
}

void gic_set_edge(unsigned int id)
{
    /*
     * Two bits per interrupt, the upper one 1 for edge. The word is shared
     * with 15 other interrupts, possibly the other core's: a read-modify-write
     * with IRQs masked, which is enough as long as the other core does not
     * reconfigure its interrupts in the same word at the same moment.
     */
    uint32_t cpsr;

    if (id >= n_irqs || id < 32U)   /* SGIs and PPIs have a fixed type */
        return;
    __asm__ volatile("mrs %0, cpsr\n\tcpsid i" : "=r"(cpsr) :: "memory");
    GICD_ICFGR(id / 16U) |= 2U << (2U * (id % 16U));
    __asm__ volatile("msr cpsr_c, %0" :: "r"(cpsr) : "memory");
}

void gic_enable_sgi(unsigned int id, uint8_t priority)
{
    if (id >= GIC_SGI_COUNT)
        return;
    /* Banked per core: this core's priority and enable for that SGI */
    GICD_IPRIORITYR(id) = priority;
    GICD_ISENABLER(0) = 1U << id;
}

void gic_send_sgi(unsigned int id, unsigned int core)
{
    if (id >= GIC_SGI_COUNT || core > 1U)
        return;
    /* Target list filter 0: to the cores in the list, here just `core` */
    GICD_SGIR = ((1U << core) << 16) | id;
}
