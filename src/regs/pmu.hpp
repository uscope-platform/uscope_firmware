// pmu.hpp - PMU_GLOBAL registers the firmware reads (LPD)

#ifndef USCOPE_REGS_PMU_HPP
#define USCOPE_REGS_PMU_HPP

#include <cstdint>

#include "reg.hpp"

namespace uscope::regs::pmu {

// PWR_STATE: the power islands that are on. Read only.
struct PwrState {
    std::uint32_t acpu0     : 1 = 0;     // bit 0
    std::uint32_t acpu1     : 1 = 0;     // bit 1
    std::uint32_t acpu2     : 1 = 0;     // bit 2
    std::uint32_t acpu3     : 1 = 0;     // bit 3
    std::uint32_t pp0       : 1 = 0;     // bit 4   GPU pixel processor 0
    std::uint32_t pp1       : 1 = 0;     // bit 5
    std::uint32_t reserved0 : 1 = 0;     // bit 6
    std::uint32_t l2_bank0  : 1 = 0;     // bit 7
    std::uint32_t reserved1 : 2 = 0;     // bits 8-9
    std::uint32_t r5_0      : 1 = 0;     // bit 10
    std::uint32_t r5_1      : 1 = 0;     // bit 11
    std::uint32_t tcm0a     : 1 = 0;     // bit 12  R5_0's ATCM
    std::uint32_t tcm0b     : 1 = 0;     // bit 13  R5_0's BTCM
    std::uint32_t tcm1a     : 1 = 0;     // bit 14  R5_1's ATCM
    std::uint32_t tcm1b     : 1 = 0;     // bit 15  R5_1's BTCM
    std::uint32_t ocm_bank0 : 1 = 0;     // bit 16
    std::uint32_t ocm_bank1 : 1 = 0;     // bit 17
    std::uint32_t ocm_bank2 : 1 = 0;     // bit 18
    std::uint32_t ocm_bank3 : 1 = 0;     // bit 19
    std::uint32_t usb0      : 1 = 0;     // bit 20
    std::uint32_t usb1      : 1 = 0;     // bit 21
    std::uint32_t fp        : 1 = 0;     // bit 22  the full-power domain
    std::uint32_t pl        : 1 = 0;     // bit 23
    std::uint32_t reserved3 : 8 = 0;
};
static_assert(check_bit(PwrState{.r5_0 = 1}, 10));
static_assert(check_bit(PwrState{.r5_1 = 1}, 11));
static_assert(check_bit(PwrState{.tcm0a = 1}, 12));
static_assert(check_bit(PwrState{.tcm1b = 1}, 15));
static_assert(check_bit(PwrState{.pl = 1}, 23));

constexpr Register<PwrState, 0xFFD80100> pwr_state;

} // namespace uscope::regs::pmu

#endif // USCOPE_REGS_PMU_HPP
