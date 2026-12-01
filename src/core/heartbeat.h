/*
 * heartbeat.h - this core's sign of life, for the other core to read
 *
 * 32 bytes just below the crash record, at the end of BTCM: R5 address
 * 0x2FFC0, 0xFFE2FFC0 (R5_0) or 0xFFEBFFC0 (R5_1) from the other core and
 * from Linux. The event loop counts its wake-ups in it; R5_0 supervises R5_1
 * by watching R5_1's count (EventLoop::supervise_r5_1()).
 *
 * Cleared at boot; `magic` is set once the event loop runs. A core that
 * panicked keeps its magic: its crash record, right after the heartbeat,
 * says it stopped itself.
 */

#ifndef HEARTBEAT_H
#define HEARTBEAT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HEARTBEAT_MAGIC         0x54414542U     /* "BEAT" */

/* R5_1's heartbeat, as R5_0 and Linux see it */
#define HEARTBEAT_R5_1_ADDR     0xFFEBFFC0U

struct heartbeat {
    uint32_t magic;         /* HEARTBEAT_MAGIC while the event loop runs, else 0 */
    uint32_t loop;          /* event loop wake-ups */
    uint32_t irq;           /* heartbeat_irq() calls: the application's interrupts */
    uint32_t reserved[5];
};

extern volatile struct heartbeat heartbeat;

/* The event loop is running: set the magic */
void heartbeat_start(void);

/* One event loop wake-up. Background only: the single writer of `loop`. */
static inline void heartbeat_loop(void)
{
    heartbeat.loop = heartbeat.loop + 1U;
}

/*
 * One interrupt of the application, e.g. its control loop's: call it from
 * the handler. Interrupt handlers only, all at one level (FIQ, or IRQ): the
 * single writer of `irq`.
 */
static inline void heartbeat_irq(void)
{
    heartbeat.irq = heartbeat.irq + 1U;
}

#ifdef __cplusplus
}
#endif

#endif /* HEARTBEAT_H */
