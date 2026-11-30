// rtc.hpp - register map of the real time clock (LPD)
//
// Linux keeps it (rtc-zynqmp driver): it sets the system time from it at
// boot and writes the system time back to it.

#ifndef USCOPE_REGS_RTC_HPP
#define USCOPE_REGS_RTC_HPP

#include <cstddef>
#include <cstdint>

#include "reg.hpp"

namespace uscope::regs::rtc {

// RTC_INT_STATUS
struct IntStatus {
    std::uint32_t seconds  : 1 = 0;      // bit 0  a second ticked (cleared by Linux when it sets the time)
    std::uint32_t alarm    : 1 = 0;      // bit 1
    std::uint32_t reserved : 30 = 0;
};
static_assert(check_bit(IntStatus{.seconds = 1}, 0));
static_assert(check_bit(IntStatus{.alarm = 1}, 1));

struct Block {
    Reg<std::uint32_t> set_time_write;  // 0x00  seconds since 1970, takes effect a second later
    Reg<std::uint32_t> set_time_read;   // 0x04  what was last written to set_time_write
    Reg<std::uint32_t> calib_write;     // 0x08
    Reg<std::uint32_t> calib_read;      // 0x0C
    Reg<std::uint32_t> current_time;    // 0x10  seconds since 1970 (UTC)
    Reg<std::uint32_t> current_tick;    // 0x14
    Reg<std::uint32_t> alarm;           // 0x18
    Reg<std::uint32_t> reserved;        // 0x1C  unused
    Reg<IntStatus> int_status;          // 0x20
};
static_assert(offsetof(Block, current_time) == 0x10);
static_assert(offsetof(Block, int_status) == 0x20);

constexpr Peripheral<Block, 0xFFA60000> rtc;

} // namespace uscope::regs::rtc

#endif // USCOPE_REGS_RTC_HPP
