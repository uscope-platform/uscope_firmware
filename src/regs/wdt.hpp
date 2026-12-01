// wdt.hpp - register map of the system watchdog timers (Cadence SWDT)
//
// Two identical blocks: the LPD one (in the RPU's power domain) and the FPD
// one. Each is a 24-bit down counter: a restart loads it with
// (crv << 12) | 0xFFF, and at zero it raises its interrupt and/or its reset
// output (to the PMU's error manager), as `mode` says. The mode, control and
// restart registers only take a write that carries their key.

#ifndef USCOPE_REGS_WDT_HPP
#define USCOPE_REGS_WDT_HPP

#include <cstddef>
#include <cstdint>

#include "reg.hpp"

namespace uscope::regs::wdt {

// MODE: a write without zkey = mode_key is ignored
struct Mode {
    std::uint32_t wden      : 1 = 0;     // bit 0      counter running
    std::uint32_t rsten     : 1 = 0;     // bit 1      at zero, assert the reset output
    std::uint32_t irqen     : 1 = 0;     // bit 2      at zero, raise the interrupt
    std::uint32_t reserved0 : 1 = 0;     // bit 3
    std::uint32_t rstln     : 3 = 0;     // bits 4-6   reset pulse: 2^(rstln + 1) pclk cycles
    std::uint32_t irqln     : 2 = 0;     // bits 7-8   interrupt pulse: 2^(irqln + 2) pclk cycles
    std::uint32_t reserved1 : 3 = 0;     // bits 9-11
    std::uint32_t zkey      : 12 = 0;    // bits 12-23 mode_key, or the write is ignored
    std::uint32_t reserved2 : 8 = 0;
};
static_assert(check_bit(Mode{.wden = 1}, 0));
static_assert(check_bit(Mode{.rsten = 1}, 1));
static_assert(check_bit(Mode{.irqen = 1}, 2));
static_assert(check_bit(Mode{.rstln = 1}, 4));
static_assert(check_bit(Mode{.irqln = 1}, 7));
static_assert(check_bit(Mode{.zkey = 1}, 12));

constexpr std::uint32_t mode_key = 0xABC;

// CONTROL: a write without ckey = control_key is ignored
struct Control {
    std::uint32_t clksel   : 2 = 0;      // bits 0-1   prescaler: clock / 8, 64, 512, 4096
    std::uint32_t crv      : 12 = 0;     // bits 2-13  restart value, top 12 bits of the counter
    std::uint32_t ckey     : 12 = 0;     // bits 14-25 control_key, or the write is ignored
    std::uint32_t reserved : 6 = 0;
};
static_assert(check_bit(Control{.clksel = 1}, 0));
static_assert(check_bit(Control{.crv = 1}, 2));
static_assert(check_bit(Control{.ckey = 1}, 14));

constexpr std::uint32_t control_key = 0x248;

// The counter is 24 bits; CRV sets its top 12 (bits 12-23) and a restart
// fills the bits below with ones: it reloads (CRV << crv_shift) | 0xFFF
constexpr unsigned counter_bits = 24;
constexpr unsigned crv_shift = 12;

// Prescaler of each clksel value
constexpr std::uint32_t prescaler[4] = {8, 64, 512, 4096};

// STATUS
struct Status {
    std::uint32_t wdz      : 1 = 0;      // bit 0  the counter reached zero (cleared by a restart)
    std::uint32_t reserved : 31 = 0;
};
static_assert(check_bit(Status{.wdz = 1}, 0));

struct Block {
    Reg<Mode> mode;                     // 0x00
    Reg<Control> control;               // 0x04
    Reg<std::uint32_t> restart;         // 0x08  write restart_key: reload the counter
    Reg<Status> status;                 // 0x0C  read only
};
static_assert(offsetof(Block, control) == 0x04);
static_assert(offsetof(Block, restart) == 0x08);
static_assert(offsetof(Block, status) == 0x0C);

constexpr std::uint32_t restart_key = 0x1999;

constexpr Peripheral<Block, 0xFF150000> lpd;
constexpr Peripheral<Block, 0xFD4D0000> fpd;

// RPU GIC interrupts (edge: a pulse of 2^(irqln + 2) cycles)
constexpr unsigned lpd_irq = 84;        // SPI 52
constexpr unsigned fpd_irq = 145;       // SPI 113

} // namespace uscope::regs::wdt

#endif // USCOPE_REGS_WDT_HPP
