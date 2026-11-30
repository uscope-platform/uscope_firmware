// ipi.hpp - register map of the inter-processor interrupts (IPI) and their
// message buffers

#ifndef USCOPE_REGS_IPI_HPP
#define USCOPE_REGS_IPI_HPP

#include <bit>
#include <cstddef>
#include <cstdint>

#include "reg.hpp"

namespace uscope::regs::ipi {

// The channels, one bit each, in the layout every channel register uses
// (TRIG, OBS, ISR, IMR, IER, IDR)
struct Channels {
    std::uint32_t apu       : 1 = 0;     // bit 0   channel 0
    std::uint32_t reserved0 : 7 = 0;
    std::uint32_t rpu0      : 1 = 0;     // bit 8   channel 1
    std::uint32_t rpu1      : 1 = 0;     // bit 9   channel 2
    std::uint32_t reserved1 : 6 = 0;
    std::uint32_t pmu0      : 1 = 0;     // bit 16  channel 3
    std::uint32_t pmu1      : 1 = 0;     // bit 17  channel 4
    std::uint32_t pmu2      : 1 = 0;     // bit 18  channel 5
    std::uint32_t pmu3      : 1 = 0;     // bit 19  channel 6
    std::uint32_t reserved2 : 4 = 0;
    std::uint32_t pl0       : 1 = 0;     // bit 24  channel 7: Linux, here
    std::uint32_t pl1       : 1 = 0;     // bit 25  channel 8
    std::uint32_t pl2       : 1 = 0;     // bit 26  channel 9
    std::uint32_t pl3       : 1 = 0;     // bit 27  channel 10
    std::uint32_t reserved3 : 4 = 0;
};
static_assert(check_bit(Channels{.apu = 1}, 0));
static_assert(check_bit(Channels{.rpu0 = 1}, 8));
static_assert(check_bit(Channels{.rpu1 = 1}, 9));
static_assert(check_bit(Channels{.pmu0 = 1}, 16));
static_assert(check_bit(Channels{.pmu3 = 1}, 19));
static_assert(check_bit(Channels{.pl0 = 1}, 24));
static_assert(check_bit(Channels{.pl3 = 1}, 27));

// A set of channels as the plain number the C API uses (IPI_LINUX...), and back
[[gnu::always_inline]] constexpr std::uint32_t mask(Channels set) { return std::bit_cast<std::uint32_t>(set); }
[[gnu::always_inline]] constexpr Channels channels(std::uint32_t value) { return std::bit_cast<Channels>(value); }

// Set operations: union, intersection, complement, and "not empty". Always
// inlined: each is one instruction, used in the IPI interrupt
[[gnu::always_inline]] constexpr Channels operator|(Channels a, Channels b) { return channels(mask(a) | mask(b)); }
[[gnu::always_inline]] constexpr Channels operator&(Channels a, Channels b) { return channels(mask(a) & mask(b)); }
[[gnu::always_inline]] constexpr Channels operator~(Channels a) { return channels(~mask(a)); }
[[gnu::always_inline]] constexpr bool any(Channels a) { return mask(a) != 0; }

constexpr Channels all_channels{.apu = 1, .rpu0 = 1, .rpu1 = 1,
                                .pmu0 = 1, .pmu1 = 1, .pmu2 = 1, .pmu3 = 1,
                                .pl0 = 1, .pl1 = 1, .pl2 = 1, .pl3 = 1};

// One IPI channel's registers. Each holds a set of channels.
struct Block {
    Reg<Channels> trig;               // 0x00  write: ring those channels
    Reg<Channels> obs;                // 0x04  our doorbells not yet acknowledged
    Reg<std::uint32_t> reserved[2];   // 0x08-0x0C  unused
    Reg<Channels> isr;                // 0x10  who rang us; write 1 to acknowledge
    Reg<Channels> imr;                // 0x14  masked sources
    Reg<Channels> ier;                // 0x18  write 1: unmask
    Reg<Channels> idr;                // 0x1C  write 1: mask
};
static_assert(offsetof(Block, isr) == 0x10);
static_assert(offsetof(Block, idr) == 0x1C);

// Register block of channel n (0..10)
constexpr std::uintptr_t channel_address(unsigned n)
{
    constexpr std::uintptr_t address[] = {
        0xFF300000,                                         // 0  APU
        0xFF310000,                                         // 1  RPU0
        0xFF320000,                                         // 2  RPU1
        0xFF330000, 0xFF331000, 0xFF332000, 0xFF333000,     // 3-6  PMU
        0xFF340000, 0xFF350000, 0xFF360000, 0xFF370000,     // 7-10  PL (7: Linux here)
    };
    return address[n];
}

template <unsigned N>
constexpr Peripheral<Block, channel_address(N)> channel{};

// RPU GIC interrupts of the RPU channels
constexpr unsigned irq_channel1 = 65;
constexpr unsigned irq_channel2 = 66;

// Message buffers: a 512-byte region per buffered channel, a 64-byte slot per
// destination, the request first; both halves written by the region's owner
struct Slot {
    Reg<std::uint32_t> request[8];    // 0x00
    Reg<std::uint32_t> response[8];   // 0x20
};
struct Buffers {
    Slot slot[8][8];                  // [owner][target], by slot index
};
static_assert(sizeof(Slot) == 0x40 && sizeof(Buffers) == 0x1000);

constexpr Peripheral<Buffers, 0xFF990000> buffers;

// Slot index of channel n in the buffers (buffered channels only)
constexpr unsigned slot(unsigned n)
{
    constexpr unsigned index[] = {
        2,              // 0  APU
        0, 1,           // 1-2  RPU0, RPU1
        7, 7, 7, 7,     // 3-6  PMU (one region for all four)
        3, 4, 5, 6,     // 7-10
    };
    return index[n];
}

// The buffers the device tree gives Linux's channel 7 (ipi_7_to_ipi_1 / _2)
static_assert(offsetof(Buffers, slot[slot(7)][slot(1)]) == 0x600, "Linux -> RPU0 request");
static_assert(offsetof(Buffers, slot[slot(1)][slot(7)]) == 0x0C0, "RPU0 -> Linux request");
static_assert(offsetof(Buffers, slot[slot(7)][slot(2)]) == 0x640, "Linux -> RPU1 request");
static_assert(offsetof(Buffers, slot[slot(2)][slot(7)]) == 0x2C0, "RPU1 -> Linux request");

} // namespace uscope::regs::ipi

#endif // USCOPE_REGS_IPI_HPP
