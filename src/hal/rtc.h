/*
 * rtc.h - wall-clock time from the real time clock Linux keeps
 *
 * Read only: Linux owns the RTC (rtc-zynqmp driver) and sets it. One second
 * resolution, UTC, and it jumps when Linux corrects the time: for printing
 * a date, not for measuring intervals (ttc_now() on R5_0).
 */

#ifndef RTC_H
#define RTC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Seconds since 1970-01-01, UTC */
uint32_t rtc_seconds(void);

#ifdef __cplusplus
}
#endif

#endif /* RTC_H */
