/*
 * wdt.h - the LPD system watchdog (SWDT, 0xFF150000)
 *
 * The LPD SWDT sits in the RPU's own power domain. Only one core may use it:
 * R5_0's event loop does (EventLoop::set_watchdog()). Linux's cdns-wdt may
 * bind to it too, but nothing on Linux may open its watchdog device.
 *
 * It counts down from the timeout and must be kicked (wdt_kick()) before it
 * reaches zero. What happens at zero is chosen at start:
 *
 *   WDT_ACTION_IRQ    the interrupt (GIC 84, edge) calls the handler given
 *                     to wdt_start(). The counter stays at zero until the
 *                     next kick. Nothing happens while IRQs stay masked or
 *                     an interrupt of the same or a higher priority is
 *                     being handled.
 *   WDT_ACTION_RESET  the reset output goes to the PMU's error manager, which
 *                     does what the PMU firmware is configured to do for an
 *                     LPD SWDT error (often a system reset). Catches any
 *                     hang, but leaves no crash record.
 *
 * The counter is clocked at WDT_CLK_HZ (LPD_LSBUS through IOU_SLCR
 * WDT_CLK_SEL = 0, its reset value: from the hardware design, like TTC3's
 * clock) through a prescaler of 8, 64, 512 or 4096; wdt_start() picks the
 * smallest that fits the timeout. The timeout is rounded up to 4096
 * prescaled counts: 0.33 ms steps up to 1.34 s, up to 687 s at most.
 *
 * It keeps counting while the core is halted, by a debugger, by remoteproc
 * stopping it, or in panic(): with WDT_ACTION_RESET, any of those ends in the
 * PMU's reset once the timeout runs out. A new firmware's wdt_start() takes
 * over a watchdog left running.
 */

#ifndef WDT_H
#define WDT_H

#include <stdbool.h>
#include <stdint.h>

#include "gic.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WDT_CLK_HZ          100000000U  /* LPD_LSBUS, from the hardware design */
#define WDT_MAX_TIMEOUT_MS  687194U     /* 2^24 counts of clock / 4096 */

enum wdt_action {
    WDT_ACTION_IRQ = 0,     /* interrupt: call the handler */
    WDT_ACTION_RESET = 1,   /* reset output to the PMU's error manager */
};

/*
 * Start the watchdog: it expires `timeout_ms` (1 to WDT_MAX_TIMEOUT_MS)
 * after this call or the last wdt_kick(), rounded up. For WDT_ACTION_IRQ,
 * handler(ctx) is connected at `priority` (gic_connect()) and runs on
 * expiry, once IRQs are enabled; it needs gic_init(). For WDT_ACTION_RESET
 * `handler` and `priority` are ignored. Restarting a running watchdog
 * reprograms it. Returns 0, or -1 if the timeout is out of range, `handler`
 * is missing for WDT_ACTION_IRQ, or the interrupt could not be connected.
 */
int wdt_start(uint32_t timeout_ms, enum wdt_action action, gic_handler_t handler,
              void *ctx, uint8_t priority);

/* Restart the countdown. In TCM: one store, plus the call. */
void wdt_kick(void);

/* Stop the watchdog and disconnect its interrupt */
void wdt_stop(void);

/* True between a successful wdt_start() and wdt_stop() */
bool wdt_running(void);

/* The timeout the last successful wdt_start() set, rounded up, in
 * microseconds; it stays after wdt_stop() */
uint32_t wdt_timeout_us(void);

#ifdef __cplusplus
}
#endif

#endif /* WDT_H */
