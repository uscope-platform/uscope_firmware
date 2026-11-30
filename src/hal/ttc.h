/*
 * ttc.h - TTC3, the triple timer counter used for the periodic tick and
 * for timestamps
 *
 * TTC3 (0xFF140000) is enabled in the hardware design and out of reset after
 * boot, clocked at 100 MHz from LPD_LSBUS, but absent from the Linux device
 * tree: Linux never touches it. (TTC0 drives the fan through pwm-fan, TTC1
 * is the Cadence PWM driver's, TTC2 is a "uio" node.) Its counters are 32
 * bits wide, and this driver runs them without the prescaler:
 *
 *   counter 0   interval mode, the tick: interrupts every period (GIC 77)
 *   counter 1   free-running, the timestamp: ttc_now(), 10 ns per count,
 *               wraps every 42.9 s
 *   counter 2   unused (GIC 79)
 *
 * Only one core may use it: R5_0's scheduler does.
 */

#ifndef TTC_H
#define TTC_H

#include <stdint.h>

#include "gic.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TTC_CLK_HZ          100000000U  /* LPD_LSBUS, from the hardware design */
#define TTC_NS_PER_COUNT    10U

/*
 * Start the free-running timestamp counter. Idempotent. ttc_tick_start()
 * calls it too.
 */
void ttc_timestamp_start(void);

/* Timestamp: counts of 10 ns, wrapping at 2^32. Differences of two
 * timestamps are right across a wrap as long as they are below 42.9 s.
 * In TCM: one load, plus the call. */
uint32_t ttc_now(void);

/* Timestamp counts to microseconds and nanoseconds */
static inline uint32_t ttc_counts_to_us(uint32_t counts) { return counts / (TTC_CLK_HZ / 1000000U); }
static inline uint32_t ttc_counts_to_ns(uint32_t counts) { return counts * TTC_NS_PER_COUNT; }

/*
 * Call handler(ctx) every `period_us` microseconds (1 to 42 949 672), from
 * the tick interrupt, at `priority` (gic_connect()). Starts the timestamp
 * counter as well. Needs gic_init(); the tick fires once IRQs are enabled.
 * Returns 0, or -1 if the period is out of range or the interrupt could not
 * be connected.
 */
int ttc_tick_start(uint32_t period_us, gic_handler_t handler, void *ctx, uint8_t priority);

/* Tick period in timestamp counts, as set by ttc_tick_start() */
uint32_t ttc_tick_period(void);

#ifdef __cplusplus
}
#endif

#endif /* TTC_H */
