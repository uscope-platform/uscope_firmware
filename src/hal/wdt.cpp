// wdt.cpp - the LPD system watchdog

#include "wdt.h"

#include <cstdint>

#include "regs/wdt.hpp"
#include "tcm.h"

using namespace uscope::regs;

namespace {

constexpr auto dog = wdt::lpd;
constexpr unsigned dog_irq = wdt::lpd_irq;
constexpr std::uint32_t clk_period_ns = 1'000'000'000 / WDT_CLK_HZ;   // 10 ns

gic_handler_t expiry_handler;
void *expiry_ctx;
bool running;
std::uint32_t timeout_us;

void wdt_irq(void *)
{
    // Edge-triggered, nothing to clear: the counter stays at zero (status.wdz)
    // until the next kick
    expiry_handler(expiry_ctx);
}

void disable()
{
    dog->mode.write({.zkey = wdt::mode_key});
    gic_disable(dog_irq);
}

} // namespace

int wdt_start(uint32_t timeout_ms, enum wdt_action action, gic_handler_t handler,
              void *ctx, uint8_t priority)
{
    const bool irq = action == WDT_ACTION_IRQ;

    if (timeout_ms == 0 || timeout_ms > WDT_MAX_TIMEOUT_MS || (irq && !handler))
        return -1;

    const std::uint64_t timeout_ns = std::uint64_t(timeout_ms) * 1'000'000;

    // Prescaler: the smallest whose full count lasts longer than the timeout
    std::uint32_t clksel = 0;
    while (timeout_ns >= (std::uint64_t(wdt::prescaler[clksel]) * clk_period_ns << wdt::counter_bits))
        clksel++;

    // Prescaled clock period: how long one counter tick lasts
    const std::uint32_t tick_ns = wdt::prescaler[clksel] * clk_period_ns;

    // The timeout in counter ticks. CRV is its top bits: a kick reloads the
    // counter with those and the bits below all ones, at least that many ticks.
    const std::uint32_t ticks = timeout_ns / tick_ns;
    const std::uint32_t crv = ticks >> wdt::crv_shift;

    disable();
    running = false;

    dog->control.write({.clksel = clksel, .crv = crv, .ckey = wdt::control_key});
    dog->restart.write(wdt::restart_key);

    if (irq) {
        expiry_handler = handler;
        expiry_ctx = ctx;
        if (gic_connect(dog_irq, wdt_irq, nullptr, priority) != 0)
            return -1;
        gic_set_edge(dog_irq);
        gic_enable(dog_irq);
    }

    // Pulses: reset 16 cycles (as Linux's cadence_wdt), interrupt 32 cycles
    dog->mode.write({.wden = 1,
                     .rsten = irq ? 0u : 1u,
                     .irqen = irq ? 1u : 0u,
                     .rstln = 3,
                     .irqln = 3,
                     .zkey = wdt::mode_key});

    running = true;
    timeout_us = static_cast<std::uint32_t>((std::uint64_t(crv + 1) << wdt::crv_shift) * tick_ns / 1000);
    return 0;
}

TCM_CODE void wdt_kick(void)
{
    dog->restart.write(wdt::restart_key);
}

void wdt_stop(void)
{
    disable();
    running = false;
}

bool wdt_running(void)
{
    return running;
}

uint32_t wdt_timeout_us(void)
{
    return timeout_us;
}
