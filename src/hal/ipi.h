/*
 * ipi.h - IPI doorbells between this R5 core and Linux
 *
 * Each R5 core owns one ZynqMP IPI channel; Linux (ucube_lkm, through the
 * kernel IPI mailbox driver) sits on channel 7. The pairing must match the
 * uScope node's mboxes in the device tree:
 *
 *   core   channel   registers     GIC IRQ   ucube_lkm mailboxes
 *   R5_0   1         0xFF310000    65        tx_0 / rx_0
 *   R5_1   2         0xFF320000    66        tx_1 / rx_1
 *
 * A doorbell carries no data: it only says "look at the shared memory". The
 * interrupt handler acknowledges it and records it; ipi_take() reports it.
 */

#ifndef IPI_H
#define IPI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mask bit of the Linux channel (IPI channel 7) */
#define IPI_LINUX   (1U << 24)

/*
 * Drop doorbells left from before this firmware started, accept doorbells
 * from Linux and connect the IPI interrupt. Needs gic_init() first;
 * doorbells are recorded once IRQs are enabled (irq_enable()).
 * Returns 0, or -1 if the interrupt could not be connected.
 */
int ipi_init(void);

/*
 * True if Linux rang since the last call. Doorbells that arrive in between
 * are merged into one: they carry no data, the shared memory says what to do.
 */
bool ipi_take(void);

/* Ring the channels in `dest` (e.g. IPI_LINUX) */
void ipi_notify(uint32_t dest);

/* True while a doorbell to `dest` has not been acknowledged yet */
bool ipi_busy(uint32_t dest);

static inline void ipi_notify_linux(void)
{
    ipi_notify(IPI_LINUX);
}

#ifdef __cplusplus
}
#endif

#endif /* IPI_H */
