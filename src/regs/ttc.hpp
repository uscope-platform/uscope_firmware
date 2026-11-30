// ttc.hpp - register map of the triple timer counters (TTC0-3, LPD)

#ifndef USCOPE_REGS_TTC_HPP
#define USCOPE_REGS_TTC_HPP

#include <cstddef>
#include <cstdint>

#include "reg.hpp"

namespace uscope::regs::ttc {

// Clock_Control_n
struct ClkCtrl {
    std::uint32_t prescale_en : 1 = 0;   // bit 0     divide the clock
    std::uint32_t prescale    : 4 = 0;   // bits 1-4  by 2^(prescale + 1)
    std::uint32_t ext_clock   : 1 = 0;   // bit 5     count the external clock pin
    std::uint32_t ext_edge    : 1 = 0;   // bit 6     ... on its falling edge
    std::uint32_t reserved    : 25 = 0;
};
static_assert(check_bit(ClkCtrl{.prescale_en = 1}, 0));
static_assert(check_bit(ClkCtrl{.ext_clock = 1}, 5));

// Counter_Control_n
struct CntCtrl {
    std::uint32_t disable   : 1 = 0;     // bit 0  counter stopped
    std::uint32_t interval  : 1 = 0;     // bit 1  count 0..Interval_Counter, then restart
    std::uint32_t decrement : 1 = 0;     // bit 2  count down
    std::uint32_t match     : 1 = 0;     // bit 3  match interrupts
    std::uint32_t reset     : 1 = 0;     // bit 4  restart from 0 (self-clearing)
    std::uint32_t wave_off  : 1 = 0;     // bit 5  no waveform on the pin
    std::uint32_t wave_pol  : 1 = 0;     // bit 6  waveform polarity
    std::uint32_t reserved  : 25 = 0;
};
static_assert(check_bit(CntCtrl{.disable = 1}, 0));
static_assert(check_bit(CntCtrl{.interval = 1}, 1));
static_assert(check_bit(CntCtrl{.reset = 1}, 4));
static_assert(check_bit(CntCtrl{.wave_off = 1}, 5));

// Interrupt_Register_n (clear on read) and Interrupt_Enable_n
struct Irq {
    std::uint32_t interval : 1 = 0;      // bit 0  the interval was reached
    std::uint32_t match1   : 1 = 0;      // bit 1
    std::uint32_t match2   : 1 = 0;      // bit 2
    std::uint32_t match3   : 1 = 0;      // bit 3
    std::uint32_t overflow : 1 = 0;      // bit 4
    std::uint32_t event    : 1 = 0;      // bit 5
    std::uint32_t reserved : 26 = 0;
};
static_assert(check_bit(Irq{.interval = 1}, 0));
static_assert(check_bit(Irq{.overflow = 1}, 4));

// Event_Control_Timer_n: the event timer measures the width of a pulse on
// the counter's external clock pin, in counts of the internal clock
struct EventCtrl {
    std::uint32_t enable    : 1 = 0;     // bit 0  event timer on
    std::uint32_t low_level : 1 = 0;     // bit 1  time the low level of the pulse, not the high
    std::uint32_t overflow  : 1 = 0;     // bit 2  on overflow keep counting (0: stop)
    std::uint32_t test_mode : 1 = 0;     // bit 3  pre-load the event timer with 0xFFFF0000,
                                         //        and overflow to it (with overflow = 1)
    std::uint32_t reserved  : 28 = 0;
};
static_assert(check_bit(EventCtrl{.enable = 1}, 0));
static_assert(check_bit(EventCtrl{.low_level = 1}, 1));
static_assert(check_bit(EventCtrl{.overflow = 1}, 2));
static_assert(check_bit(EventCtrl{.test_mode = 1}, 3));

// One TTC: three counters, each register repeated per counter
struct Block {
    Reg<ClkCtrl> clk_ctrl[3];          // 0x00
    Reg<CntCtrl> cnt_ctrl[3];          // 0x0C
    Reg<std::uint32_t> cnt_value[3];   // 0x18  read only
    Reg<std::uint32_t> interval[3];    // 0x24
    Reg<std::uint32_t> match[3][3];    // 0x30  [match 1-3][counter]: 0x30 + 12 * match + 4 * counter
    Reg<Irq> isr[3];                   // 0x54  clear on read
    Reg<Irq> ier[3];                   // 0x60
    Reg<EventCtrl> event_ctrl[3];      // 0x6C
    Reg<std::uint32_t> event[3];       // 0x78  read only: width of the last pulse
};
static_assert(offsetof(Block, cnt_ctrl) == 0x0C);
static_assert(offsetof(Block, cnt_value) == 0x18);
static_assert(offsetof(Block, interval) == 0x24);
static_assert(offsetof(Block, isr) == 0x54);
static_assert(offsetof(Block, ier) == 0x60);
static_assert(offsetof(Block, event_ctrl) == 0x6C);
static_assert(offsetof(Block, event) == 0x78);

constexpr Peripheral<Block, 0xFF110000> ttc0;
constexpr Peripheral<Block, 0xFF120000> ttc1;
constexpr Peripheral<Block, 0xFF130000> ttc2;
constexpr Peripheral<Block, 0xFF140000> ttc3;

// RPU GIC interrupt of counter `counter` of TTC `ttc`: three per TTC, from
// 68 (SPI 36) up
constexpr unsigned irq(unsigned ttc, unsigned counter) { return 68 + 3 * ttc + counter; }
static_assert(irq(3, 0) == 77);

} // namespace uscope::regs::ttc

#endif // USCOPE_REGS_TTC_HPP
