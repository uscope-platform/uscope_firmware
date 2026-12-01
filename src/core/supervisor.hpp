// supervisor.hpp - R5_0 watching R5_1's heartbeat
//
// R5_1 has no hardware watchdog of its own, and the worst ways it can hang (a
// PL interrupt handler that never returns, or a PL that never releases nFIQ)
// starve everything on it, so it is watched from R5_0. R5_1's event loop
// counts its wake-ups in its heartbeat (heartbeat.h), at the end of its BTCM;
// R5_0 reads the count through R5_1's global TCM address. If the count stops
// for `timeout_ms`, R5_1 has stalled: whatever starves R5_1's event loop,
// starves the count.
//
// R5_1 only wakes on interrupts, so R5_0 wakes it: every poll period
// (timeout / 4) it sends R5_1 a software interrupt through the GIC
// (GIC_SGI_WAKE). R5_1's event loop takes it, at the lowest priority and
// below its FIQ, goes round once, and counts. R5_1 needs no timer of its own.
// (sev does not reach the other R5 on the ZynqMP: the cores' event signals
// go to the PL.)
//
// R5_1 can be off, starting, running or stopped at any time; R5_0 follows it:
//
//   off       R5_1's BTCM is not powered, its heartbeat has no magic (not
//             running yet), or its crash record is complete (it stopped
//             itself in panic()): nothing is checked
//   waiting   the magic is there, but the count has not moved yet: a stale
//             heartbeat from an earlier run is not taken for a live one
//   running   the count moves: supervised
//   stalled   the count has not moved for the timeout. The handler, if any,
//             runs once, first; then R5_0 tells Linux (IPI_MSG_PEER_STALLED),
//             and ucube_lkm reports R5_1 to remoteproc as crashed. The count
//             moving again goes back to running
//
// Each transition is logged. R5_0 checks the power state before reading R5_1's
// TCM, and reads it with probe_read32(): if remoteproc powers it off between
// the check and the read, the supervisor's data abort fixup makes the read
// fail instead of panicking R5_0 (panic_set_data_abort_fixup()).

#ifndef USCOPE_SUPERVISOR_HPP
#define USCOPE_SUPERVISOR_HPP

#include <cstdint>

namespace uscope {

class Supervisor {
public:
    using Handler = void (*)(void *ctx);

    // Longest timeout: timestamps wrap every 42.9 s
    static constexpr std::uint32_t max_timeout_ms = 10'000;

    // Watch R5_1 with `timeout_ms` (4 to max_timeout_ms): call on_stall(ctx)
    // when it stalls, if given. Starts the TTC3 timestamp. Returns false if
    // the timeout is out of range.
    bool start(std::uint32_t timeout_ms, Handler on_stall, void *ctx);

    // From the event loop, every time it wakes: does nothing between poll
    // periods
    void poll();

private:
    enum class State { off, waiting, running, stalled };

    void check(std::uint32_t now);
    void report_stall(std::uint32_t loop);
    void enter(State state, const char *what);

    State state_ = State::off;
    Handler on_stall_ = nullptr;
    void *ctx_ = nullptr;
    std::uint32_t timeout_ms_ = 0;
    std::uint32_t timeout_counts_ = 0;  // in timestamp counts (ttc_now())
    std::uint32_t period_counts_ = 0;
    std::uint32_t last_poll_ = 0;
    std::uint32_t last_change_ = 0;     // when the count last moved
    std::uint32_t last_loop_ = 0;       // the count then
};

} // namespace uscope

#endif // USCOPE_SUPERVISOR_HPP
