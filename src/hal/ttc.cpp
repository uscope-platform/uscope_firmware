// ttc.cpp - TTC3: periodic tick and free-running timestamp

#include "ttc.h"

#include <cstddef>
#include <cstdint>

#include "regs/ttc.hpp"
#include "tcm.h"

using namespace uscope::regs;

namespace {

constexpr auto timer = ttc::ttc3;      // TTC3: Linux does not use it
constexpr unsigned tick = 0;            // counter 0: the tick
constexpr unsigned stamp = 1;           // counter 1: the timestamp
constexpr unsigned tick_irq = ttc::irq(3, tick);
constexpr std::uint32_t counts_per_us = TTC_CLK_HZ / 1'000'000;

gic_handler_t tick_handler;
void *tick_ctx;
std::uint32_t tick_counts;

TCM_CODE void ttc_irq(void *)
{
    // Reading clears it, and with it the (level) interrupt
    (void)timer->isr[tick].read();
    tick_handler(tick_ctx);
}

} // namespace

TCM_CODE uint32_t ttc_now(void)
{
    return timer->cnt_value[stamp].read();
}

void ttc_timestamp_start(void)
{
    const ttc::CntCtrl cnt = timer->cnt_ctrl[stamp].read();
    const ttc::ClkCtrl clk = timer->clk_ctrl[stamp].read();

    // Already free-running on the internal clock, unprescaled (an earlier start)
    if (!cnt.disable && !clk.prescale_en && !clk.ext_clock)
        return;

    timer->cnt_ctrl[stamp].write({.disable = 1, .wave_off = 1});
    timer->clk_ctrl[stamp].write({});            // internal clock, no prescaler
    timer->ier[stamp].write({});                 // no interrupts
    timer->cnt_ctrl[stamp].write({.reset = 1, .wave_off = 1});   // overflow mode, running
}

int ttc_tick_start(uint32_t period_us, gic_handler_t handler, void *ctx, uint8_t priority)
{
    if (period_us == 0 || period_us > UINT32_MAX / counts_per_us || !handler)
        return -1;
    const std::uint32_t counts = period_us * counts_per_us;

    ttc_timestamp_start();

    // Stop the tick before touching it, and drop a pending interval
    timer->cnt_ctrl[tick].write({.disable = 1, .interval = 1, .wave_off = 1});
    timer->ier[tick].write({});
    (void)timer->isr[tick].read();

    tick_handler = handler;
    tick_ctx = ctx;
    tick_counts = counts;

    if (gic_connect(tick_irq, ttc_irq, nullptr, priority) != 0)
        return -1;

    timer->clk_ctrl[tick].write({});             // internal clock, no prescaler
    timer->interval[tick].write(counts - 1);     // counts 0..counts-1: one period
    timer->ier[tick].write({.interval = 1});
    gic_enable(tick_irq);
    timer->cnt_ctrl[tick].write({.interval = 1, .reset = 1, .wave_off = 1});   // go
    return 0;
}

uint32_t ttc_tick_period(void)
{
    return tick_counts;
}
