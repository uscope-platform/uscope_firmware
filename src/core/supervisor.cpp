// supervisor.cpp - R5_0 watching R5_1's heartbeat

#include "supervisor.hpp"

#include <cstddef>
#include <cstdio>

#include "gic.h"
#include "heartbeat.h"
#include "ipi.h"
#include "panic.h"
#include "regs/pmu.hpp"
#include "ttc.h"

namespace uscope {

namespace {

constexpr std::uintptr_t peer_magic = HEARTBEAT_R5_1_ADDR + offsetof(struct heartbeat, magic);
constexpr std::uintptr_t peer_loop = HEARTBEAT_R5_1_ADDR + offsetof(struct heartbeat, loop);
constexpr std::uintptr_t peer_irq = HEARTBEAT_R5_1_ADDR + offsetof(struct heartbeat, irq);
constexpr std::uintptr_t peer_crash_magic =
    CRASH_RECORD_R5_1_ADDR + offsetof(struct crash_record, magic);
constexpr std::uint32_t counts_per_ms = TTC_CLK_HZ / 1000;

// R5_1's heartbeat and crash record, which follow each other at the end of
// its BTCM: the only memory the supervisor reads with probe_read32()
constexpr std::uintptr_t peer_status = HEARTBEAT_R5_1_ADDR;
constexpr std::uintptr_t peer_status_end = CRASH_RECORD_R5_1_ADDR + sizeof(struct crash_record);

} // namespace

/*
 * Read the word at address r0, in R5_1's status, into *r1. Returns true, or
 * false if the read aborted because remoteproc powered R5_1's TCM off (the
 * fixup below resumes it at probe_read32_fault).
 *
 * Naked, so the compiler adds nothing: the ldr is the first instruction, at
 * the function's own address, and the only one that may abort. The
 * parameters are named after the registers the calling convention puts them
 * in; only the asm reads them.
 */
extern "C" const char probe_read32_fault[];

extern "C" [[gnu::naked]] bool probe_read32([[maybe_unused]] std::uintptr_t r0,
                                              [[maybe_unused]] std::uint32_t *r1)
{
    __asm__ volatile(
        "ldr   r2, [r0]\n"             // r2 = *r0: the load that may abort
        "str   r2, [r1]\n"             // *r1 = r2
        "mov   r0, #1\n"               // return true (the result goes in r0)
        "bx    lr\n"
        ".global probe_read32_fault\n"
        "probe_read32_fault:\n"        // the fixup resumes here
        "mov   r0, #0\n"               // return false
        "bx    lr\n");
}

namespace {

/*
 * Data abort fixup (panic_set_data_abort_fixup()): R5_0 reading R5_1's status
 * just as remoteproc powered R5_1's TCM off to stop it. The supervisor checks
 * the power state first, but R5_1 can go away between that check and the
 * read. Resume the read at its failure path, so it returns false, instead of
 * panicking. Only exactly that: probe_read32()'s load (its first
 * instruction), reading R5_1's status. Any other fault is a crash.
 */
std::uintptr_t peer_read_fault(std::uintptr_t pc, std::uintptr_t far)
{
    // A Thumb function's address has bit 0 set to mark it Thumb: its first
    // instruction is at the address without it
    const std::uintptr_t probe_load = reinterpret_cast<std::uintptr_t>(probe_read32) & ~1u;
    const bool in_probe = pc == probe_load;
    const bool on_peer_status = far >= peer_status && far < peer_status_end;

    if (in_probe && on_peer_status)
        return reinterpret_cast<std::uintptr_t>(probe_read32_fault);
    return 0;
}

} // namespace

bool Supervisor::start(std::uint32_t timeout_ms, Handler on_stall, void *ctx)
{
    if (timeout_ms < 4 || timeout_ms > max_timeout_ms)
        return false;

    ttc_timestamp_start();
    panic_set_data_abort_fixup(peer_read_fault);
    on_stall_ = on_stall;
    ctx_ = ctx;
    timeout_ms_ = timeout_ms;
    timeout_counts_ = timeout_ms * counts_per_ms;
    period_counts_ = timeout_counts_ / 4;
    last_poll_ = ttc_now();
    state_ = State::off;
    return true;
}

void Supervisor::poll()
{
    const std::uint32_t now = ttc_now();

    if (now - last_poll_ < period_counts_)
        return;
    last_poll_ = now;

    // Wake R5_1's event loop, so it counts even when idle: the event loop
    // there takes GIC_SGI_WAKE, at the lowest priority, and goes round once
    gic_send_sgi(GIC_SGI_WAKE, 1);
    check(now);
}

void Supervisor::check(std::uint32_t now)
{
    std::uint32_t magic = 0;
    std::uint32_t crash_magic = 0;
    std::uint32_t loop = 0;

    // Never touch R5_1's TCM while it is powered off; and if it goes off
    // between the check and the reads, the reads fail instead of aborting.
    // A complete crash record means R5_1 stopped itself in panic(): stopped,
    // not stalled.
    const bool up = regs::pmu::pwr_state.read().tcm1b &&
                    probe_read32(peer_magic, &magic) && magic == HEARTBEAT_MAGIC &&
                    probe_read32(peer_crash_magic, &crash_magic) &&
                    crash_magic != CRASH_RECORD_MAGIC &&
                    probe_read32(peer_loop, &loop);

    if (!up) {
        if (state_ != State::off)
            enter(State::off, "stopped");
        return;
    }

    const bool moved = loop != last_loop_;

    last_loop_ = loop;
    if (moved)
        last_change_ = now;

    switch (state_) {
    case State::off:
        // A heartbeat, but maybe a stale one: wait for the count to move
        enter(State::waiting, "found, waiting for its heartbeat to move");
        break;
    case State::waiting:
        if (moved)
            enter(State::running, "supervised");
        break;
    case State::running:
        if (!moved && now - last_change_ >= timeout_counts_) {
            enter(State::stalled, nullptr);
            // The application first (e.g. tripping the PL: time-critical),
            // then Linux
            if (on_stall_)
                on_stall_(ctx_);
            report_stall(loop);
            std::printf("supervisor: R5_1 stalled, no heartbeat for %lu ms\n",
                        static_cast<unsigned long>(timeout_ms_));
        }
        break;
    case State::stalled:
        if (moved)
            enter(State::running, "heartbeat back");
        break;
    }
}

// Tell Linux: ucube_lkm reports R5_1 to remoteproc as crashed and fails its
// readers, as for a crash R5_1 reported itself
void Supervisor::report_stall(std::uint32_t loop)
{
    std::uint32_t irq = 0;

    (void)probe_read32(peer_irq, &irq);     // 0 if it cannot be read

    const ipi_msg msg = {
        .cmd = IPI_MSG_PEER_STALLED,
        .data = {1, timeout_ms_, loop, irq},
    };

    if (ipi_send(IPI_LINUX, &msg) != 0)
        std::printf("supervisor: could not tell Linux\n");
}

void Supervisor::enter(State state, const char *what)
{
    state_ = state;
    if (what)
        std::printf("supervisor: R5_1 %s\n", what);
}

} // namespace uscope
