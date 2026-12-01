// event_loop.hpp - background event loop of an R5 core
//
// Owns the plumbing between this core and Linux: interrupt controller, IPI
// messages, and the shared memory window Linux pushes through them. main()
// creates one, registers a handler per message type and calls run(), which
// never returns:
//
//     enum : std::uint32_t { MSG_ADD_ONE = 1 };     // 0 is IPC_MSG_VERSION
//
//     void add_one(volatile ipc_message &msg, std::size_t capacity, void *ctx)
//     {
//         msg.message_data[0] = msg.message_data[0] + 1;   // reply in place
//     }
//
//     int main()
//     {
//         uscope::EventLoop loop;
//         loop.on_message(MSG_ADD_ONE, add_one);
//         loop.run();
//     }
//
// A request is an ipc_message (ipc.h) at the start of the window's
// application area: Linux writes it and sends an IPI doorbell. The loop calls
// the handler registered for its message_type with the message itself; the
// handler writes its reply over it (type, size, data) and the loop rings
// Linux back. A message with no handler, or a size that does not fit, is
// answered with IPC_MSG_ERROR. Type 0, IPC_MSG_VERSION, is answered by the
// loop itself with the firmware's version text.
//
// IPI messages (ipi.h) are the management channel: Linux pushing the window,
// and the doorbell saying a request is in the window. The application's own
// data only ever goes through the window.
//
// Handlers are plain function pointers with a context pointer for the
// application's state, in a fixed table: no heap. They run in the loop, not
// in interrupt context, so they may take their time, as long as it is less
// than the watchdog's timeout if there is one.
//
// Optionally the loop runs the LPD watchdog (wdt.h), set_watchdog() before
// run(): it kicks it every time it wakes up, so the watchdog expires if the
// loop stops going round, be it a handler that hangs or interrupt handlers
// (scheduler tasks) that starve it. The loop only wakes on interrupts:
// something must interrupt more often than the timeout, e.g. R5_0's 1 ms
// scheduler tick. With WDT_ACTION_IRQ, expiry is a panic(PANIC_WATCHDOG)
// recording where the loop was stuck.

#ifndef USCOPE_EVENT_LOOP_HPP
#define USCOPE_EVENT_LOOP_HPP

#include <cstddef>
#include <cstdint>

#include "ipc.h"
#include "ipi.h"
#include "supervisor.hpp"
#include "wdt.h"

namespace uscope {

class EventLoop {
public:
    // Handler for one message type. `msg` is the request, in the window;
    // the reply goes over it. `capacity` is how many bytes of message_data
    // the reply may use. A handler that leaves message_type and message_size
    // alone replies with the same type and size.
    using Handler = void (*)(volatile ipc_message &msg, std::size_t capacity, void *ctx);

    // Most message types that can have a handler at once
    static constexpr std::size_t max_handlers = 16;

    EventLoop() = default;
    EventLoop(const EventLoop &) = delete;
    EventLoop &operator=(const EventLoop &) = delete;

    // Call `handler` for messages of `type`. Register before run(); a later
    // call for the same type replaces its handler. Returns false if the table
    // is full or `type` is reserved (IPC_MSG_VERSION, IPC_MSG_ERROR).
    bool on_message(std::uint32_t type, Handler handler, void *ctx = nullptr);

    // Text to answer IPC_MSG_VERSION with, instead of the git commit the
    // firmware was built from. It is not copied: pass a string literal, or
    // anything else that lives as long as the loop. nullptr restores the git
    // commit.
    void set_version(const char *text) { version_ = text; }

    // Run the LPD watchdog with `timeout_ms` (wdt_start()), kicked by the
    // loop. Before run(); run() panics (PANIC_ABORT) if it cannot be started.
    // With WDT_ACTION_IRQ, expiry panics (PANIC_WATCHDOG); its interrupt has
    // priority `priority`.
    void set_watchdog(std::uint32_t timeout_ms, wdt_action action = WDT_ACTION_IRQ,
                      std::uint8_t priority = watchdog_priority)
    {
        wdt_enabled_ = true;
        wdt_timeout_ms_ = timeout_ms;
        wdt_action_ = action;
        wdt_priority_ = priority;
    }

    // Strictly above the scheduler tick's (Scheduler::tick_priority, 0x80),
    // so it preempts a task running in the tick (irq_run_nested())
    static constexpr std::uint8_t watchdog_priority = 0x40;

    // GIC_SGI_WAKE, which another core sends to wake this loop: below every
    // other interrupt, and still let through by the priority mask (0xF0)
    static constexpr std::uint8_t wake_priority = 0xE0;

    // R5_0 only: watch R5_1's heartbeat (supervisor.hpp), and call
    // on_stall(ctx), if given, when it stops for `timeout_ms`. Before run();
    // run() panics (PANIC_ABORT) if it cannot be started.
    void supervise_r5_1(std::uint32_t timeout_ms, Supervisor::Handler on_stall = nullptr,
                        void *ctx = nullptr)
    {
        supervise_ = true;
        supervise_timeout_ms_ = timeout_ms;
        on_stall_ = on_stall;
        on_stall_ctx_ = ctx;
    }

    // Set up the hardware and serve events forever
    [[noreturn]] void run();

private:
    struct Entry {
        std::uint32_t type;
        Handler handler;
        void *ctx;
    };

    void init();
    void start_watchdog();
    void start_supervisor();
    void wait_for_message(ipi_msg &msg);
    void handle_message(const ipi_msg &msg);
    void map_window(std::uint32_t addr, std::uint32_t size);
    void serve_request();
    void reply_version(volatile ipc_message &msg, std::size_t capacity) const;
    const Entry *find(std::uint32_t type) const;

    Entry handlers_[max_handlers] = {};
    std::size_t n_handlers_ = 0;
    const char *version_ = nullptr;
    bool wdt_enabled_ = false;              // set_watchdog() was called
    std::uint32_t wdt_timeout_ms_ = 0;
    wdt_action wdt_action_ = WDT_ACTION_IRQ;
    std::uint8_t wdt_priority_ = watchdog_priority;
    bool supervise_ = false;                // supervise_r5_1() was called
    std::uint32_t supervise_timeout_ms_ = 0;
    Supervisor::Handler on_stall_ = nullptr;
    void *on_stall_ctx_ = nullptr;
    Supervisor supervisor_;
};

} // namespace uscope

#endif // USCOPE_EVENT_LOOP_HPP
