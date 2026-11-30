// reg.hpp - memory-mapped registers: the building blocks of the register
// maps in this directory (ttc.hpp, gic.hpp, ipi.hpp)
//
// A peripheral is a struct laid out like its register block, placed at the
// peripheral's address. Each register is a Reg<T>, where T is what the
// register holds: a plain number (std::uint32_t, std::uint8_t), or a struct
// of bitfields that lists its bits in the order of the reference manual,
// lowest bit first:
//
//     // Counter_Control: one field per bit, as in the TRM
//     struct CntCtrl {
//         std::uint32_t disable   : 1 = 0;    // bit 0
//         std::uint32_t interval  : 1 = 0;    // bit 1
//         std::uint32_t decrement : 1 = 0;    // bit 2
//         ...
//         std::uint32_t reserved  : 25 = 0;   // bits 7-31
//     };
//
//     struct TtcRegs {
//         Reg<std::uint32_t> clk_ctrl[3];     // 0x00
//         Reg<CntCtrl> cnt_ctrl[3];           // 0x0C
//         ...
//     };
//
//     constexpr Peripheral<TtcRegs, 0xFF140000> ttc3;
//
//     ttc3->cnt_ctrl[0].write({.interval = 1, .reset = 1});   // other bits 0
//     if (ttc3->cnt_ctrl[1].read().disable) ...
//
// Every field defaults to 0, so a write names only the bits it sets; the
// names must come in declaration order (C++ designated initializers).
// read() and write() always access the whole register, once.
//
// The compiler places bitfields from the lowest bit up (the Arm ABI fixes
// this), so the struct maps onto the register's bits. Each register struct
// is checked at compile time with check_bit(), which fails the build if a
// field is not where the manual says:
//
//     static_assert(check_bit(CntCtrl{.reset = 1}, 4));
//
// So are the register offsets: static_assert(offsetof(TtcRegs, cnt_ctrl) == 0x0C).

#ifndef USCOPE_REGS_REG_HPP
#define USCOPE_REGS_REG_HPP

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace uscope::regs {

namespace detail {
template <std::size_t Size> struct uint_of;
template <> struct uint_of<1> { using type = std::uint8_t; };
template <> struct uint_of<2> { using type = std::uint16_t; };
template <> struct uint_of<4> { using type = std::uint32_t; };
} // namespace detail

// What a register can hold: a number, or a struct of bitfields of the same
// size as the register
template <typename T>
concept RegisterValue = std::is_trivially_copyable_v<T> &&
                        (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4);

// One register, in place in a register block: never constructed or copied
template <RegisterValue T>
class Reg {
public:
    using value_type = T;

    Reg() = delete;
    Reg(const Reg &) = delete;
    Reg &operator=(const Reg &) = delete;

    // One access to the whole register
    T read() const { return std::bit_cast<T>(raw_type(raw_)); }
    void write(T value) { raw_ = std::bit_cast<raw_type>(value); }

private:
    using raw_type = typename detail::uint_of<sizeof(T)>::type;

    volatile raw_type raw_;
};

static_assert(sizeof(Reg<std::uint32_t>) == 4 && sizeof(Reg<std::uint8_t>) == 1);

// True if `value`, a register struct with one field set to 1, is exactly
// bit `bit` of the register: for static_assert, to check a struct against
// the manual
template <RegisterValue T>
constexpr bool check_bit(T value, unsigned bit)
{
    return std::bit_cast<typename detail::uint_of<sizeof(T)>::type>(value) == (1ull << bit);
}

// The register block `Block` at address `Address`:
//   constexpr Peripheral<TtcRegs, 0xFF140000> ttc3;
//   ttc3->interval[0].write(99'999);
template <typename Block, std::uintptr_t Address>
struct Peripheral {
    static constexpr std::uintptr_t address = Address;

    Block *operator->() const { return reinterpret_cast<Block *>(Address); }
    Block &operator*() const { return *operator->(); }
};

// For peripherals whose registers are spread out, one register at a time:

// The register at `Address`:
//   constexpr Register<Ctlr, 0xF9000000> ctlr;
//   ctlr.write({.enable = 1});
template <RegisterValue T, std::uintptr_t Address>
struct Register {
    static constexpr std::uintptr_t address = Address;

    T read() const { return reg().read(); }
    void write(T value) const { reg().write(value); }

private:
    static Reg<T> &reg() { return *reinterpret_cast<Reg<T> *>(Address); }
};

// `Count` registers of the same kind, one after the other from `Address`:
//   constexpr RegisterArray<std::uint8_t, 0xF9000400, 1024> ipriorityr;
//   ipriorityr[id].write(0xA0);
template <RegisterValue T, std::uintptr_t Address, std::size_t Count>
struct RegisterArray {
    static constexpr std::uintptr_t address = Address;
    static constexpr std::size_t size = Count;

    Reg<T> &operator[](std::size_t i) const { return reinterpret_cast<Reg<T> *>(Address)[i]; }
};

} // namespace uscope::regs

#endif // USCOPE_REGS_REG_HPP
