/*
 * ipi.c - IPI doorbells between this R5 core and Linux
 */

#include <stddef.h>

#include "gic.h"
#include "ipi.h"

#if R5_CORE == 0
#define IPI_BASE        0xFF310000U         /* IPI channel 1 */
#define IPI_IRQ         65U
#elif R5_CORE == 1
#define IPI_BASE        0xFF320000U         /* IPI channel 2 */
#define IPI_IRQ         66U
#else
#error "R5_CORE must be 0 or 1"
#endif

#define REG32(addr)     (*(volatile uint32_t *)(addr))

#define IPI_TRIG        REG32(IPI_BASE + 0x00)  /* write 1: ring that channel */
#define IPI_OBS         REG32(IPI_BASE + 0x04)  /* 1: our doorbell not yet acked */
#define IPI_ISR         REG32(IPI_BASE + 0x10)  /* who rang us, write 1 to ack */
#define IPI_IMR         REG32(IPI_BASE + 0x14)  /* 1: source masked */
#define IPI_IER         REG32(IPI_BASE + 0x18)  /* write 1: unmask source */
#define IPI_IDR         REG32(IPI_BASE + 0x1C)  /* write 1: mask source */

#define IPI_ALL_SOURCES 0x0F0F0301U             /* every channel bit on ZynqMP */

/* Doorbells from Linux: counted by the IRQ handler, consumed by ipi_take() */
static volatile uint32_t rung;
static uint32_t taken;

static void ipi_irq(void *unused)
{
    uint32_t sources;

    (void)unused;

    sources = IPI_ISR & ~IPI_IMR;
    /*
     * Acknowledge at once: the sender's mailbox driver waits for its OBS bit
     * to clear. A doorbell that arrives later sets ISR again and fires a new
     * interrupt.
     */
    IPI_ISR = sources;

    if (sources & IPI_LINUX) {
        rung++;
        /*
         * Set the event register: a background waiting in wfe wakes up, and
         * one about to execute wfe returns at once instead of sleeping
         * through this doorbell.
         */
        __asm__ volatile("sev" ::: "memory");
    }
}

int ipi_init(void)
{
    IPI_IDR = IPI_ALL_SOURCES;      /* only Linux may ring us */
    IPI_ISR = IPI_ALL_SOURCES;      /* drop anything from before we started */

    if (gic_connect(IPI_IRQ, ipi_irq, NULL, GIC_PRIO_DEFAULT) != 0)
        return -1;

    IPI_IER = IPI_LINUX;
    gic_enable(IPI_IRQ);
    return 0;
}

bool ipi_take(void)
{
    /* Only the IRQ handler writes `rung`: comparing counts cannot lose one */
    uint32_t now = rung;

    if (now == taken)
        return false;
    taken = now;
    return true;
}

void ipi_notify(uint32_t dest)
{
    /* Whatever was written to shared memory must be visible first */
    __asm__ volatile("dsb" ::: "memory");
    IPI_TRIG = dest;
}

bool ipi_busy(uint32_t dest)
{
    return (IPI_OBS & dest) != 0U;
}
