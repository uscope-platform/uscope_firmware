// event_loop.cpp - background event loop of an R5 core

#include "event_loop.hpp"

#include <bit>
#include <cstdio>
#include <initializer_list>

#include "git_version.h"
#include "gic.h"
#include "heartbeat.h"
#include "regs/pmu.hpp"
#include "ipi.h"
#include "panic.h"
#include "shm.h"
#include "wdt.h"

namespace uscope {

static_assert(sizeof(ipc_message) == IPC_HEADER_SIZE, "ipc_message header must be 8 bytes");

void EventLoop::run()
{
    init();

    for (;;) {
        ipi_msg msg;

        wait_for_message(msg);
        handle_message(msg);
    }
}

void EventLoop::init()
{
    // Linux sends the shared memory window as remoteproc starts the core, or
    // when ucube_lkm loads: it arrives as a message like any other, possibly
    // already waiting when the IPI interrupt is enabled
    gic_init();
    ipi_init();

    // The other core can wake this loop (R5_0's supervisor wakes R5_1's):
    // the lowest priority that is let through, below everything else
    gic_enable_sgi(GIC_SGI_WAKE, wake_priority);

    if (wdt_enabled_)
        start_watchdog();
    if (supervise_)
        start_supervisor();
    heartbeat_start();
    irq_enable();
}

namespace {

// WDT_ACTION_IRQ: the loop stopped going round
void watchdog_expired(void *)
{
    panic_interrupted(PANIC_WATCHDOG, nullptr);
}

} // namespace

void EventLoop::start_supervisor()
{
    if (R5_CORE != 0)
        panic(PANIC_ABORT, "supervisor: only R5_0 supervises R5_1");
    if (!supervisor_.start(supervise_timeout_ms_, on_stall_, on_stall_ctx_))
        panic(PANIC_ABORT, "supervisor: cannot start it");
    std::printf("supervisor: watching R5_1, %lu ms\n",
                static_cast<unsigned long>(supervise_timeout_ms_));
    std::printf("supervisor: PWR_STATE 0x%08lx\n",
                static_cast<unsigned long>(
                    std::bit_cast<std::uint32_t>(uscope::regs::pmu::pwr_state.read())));
}

void EventLoop::start_watchdog()
{
    if (wdt_start(wdt_timeout_ms_, wdt_action_, watchdog_expired, nullptr, wdt_priority_) != 0)
        panic(PANIC_ABORT, "watchdog: cannot start it");
    std::printf("watchdog: %lu us, on expiry %s\n",
                static_cast<unsigned long>(wdt_timeout_us()),
                wdt_action_ == WDT_ACTION_IRQ ? "panic" : "PMU reset");
}

// Sleep until a message arrives, without ever masking interrupts. The IPI
// interrupt handler queues the message and then executes sev, which sets this
// core's event register. If the message lands between ipi_receive() and wfe,
// the event register is already set and wfe returns at once; otherwise the
// core sleeps until the interrupt wakes it. A wake-up for any other reason
// (another interrupt, such as the other core's GIC_SGI_WAKE) just goes round the loop
// again, kicking the watchdog: every interrupt taken wakes wfe, so with a
// periodic one (the scheduler tick) the loop goes round at least that often.
void EventLoop::wait_for_message(ipi_msg &msg)
{
    for (;;) {
        heartbeat_loop();
        if (wdt_enabled_)
            wdt_kick();
        if (supervise_)
            supervisor_.poll();
        if (ipi_receive(IPI_LINUX, &msg))
            return;
        __asm__ volatile("wfe" ::: "memory");
    }
}

void EventLoop::handle_message(const ipi_msg &msg)
{
    switch (msg.cmd) {
    case IPI_MSG_SHM_WINDOW:
        map_window(msg.data[0], msg.data[1]);
        break;
    case IPI_MSG_DOORBELL:
        serve_request();
        break;
    default:
        // A message this firmware does not know: ucube_lkm is newer or older
        printf("ipi: unknown message 0x%08lx\n", static_cast<unsigned long>(msg.cmd));
        break;
    }
}

void EventLoop::map_window(std::uint32_t addr, std::uint32_t size)
{
    // The same window can come twice (sent at module load while the core was
    // starting, then again by the start hook): remapping it would reset the log
    if (shm_base() == reinterpret_cast<volatile void *>(addr) && shm_size() == size)
        return;

    if (shm_init(addr, size) != 0) {
        // Not mappable (see shm_init()): the previous window, if any, stays.
        // Without one, this only shows as lost bytes in the next log.
        printf("shm: cannot map the window at 0x%08lx, %lu bytes\n",
               static_cast<unsigned long>(addr), static_cast<unsigned long>(size));
    }
}

bool EventLoop::on_message(std::uint32_t type, Handler handler, void *ctx)
{
    if (type == IPC_MSG_ERROR || type == IPC_MSG_VERSION || !handler)
        return false;

    for (std::size_t i = 0; i < n_handlers_; i++) {
        if (handlers_[i].type == type) {
            handlers_[i] = {type, handler, ctx};
            return true;
        }
    }

    if (n_handlers_ == max_handlers)
        return false;
    handlers_[n_handlers_++] = {type, handler, ctx};
    return true;
}

const EventLoop::Entry *EventLoop::find(std::uint32_t type) const
{
    for (std::size_t i = 0; i < n_handlers_; i++)
        if (handlers_[i].type == type)
            return &handlers_[i];
    return nullptr;
}

namespace {

// Rewrite `msg` as the error reply for a message of type `type`
void reply_error(volatile ipc_message &msg, std::uint32_t code, std::uint32_t type)
{
    msg.message_type = IPC_MSG_ERROR;
    msg.message_size = 8;
    msg.message_data[0] = code;
    msg.message_data[1] = type;
}

} // namespace

// Where this image runs, as the build linked it (CMake's R5_DDR option)
constexpr const char *memory_suffix = R5_DDR ? " (DDR)" : " (TCM)";

// Answer IPC_MSG_VERSION: the version text, then where the image runs
void EventLoop::reply_version(volatile ipc_message &msg, std::size_t capacity) const
{
    const char *text = version_ ? version_ : USCOPE_GIT_VERSION;
    volatile char *out = reinterpret_cast<volatile char *>(msg.message_data);
    std::size_t n = 0;

    for (const char *part : {text, memory_suffix})
        for (const char *c = part; *c != '\0' && n < capacity; c++)
            out[n++] = *c;

    msg.message_type = IPC_MSG_VERSION;
    msg.message_size = n;

    std::printf("version: %s%s\n", text, memory_suffix);
}

void EventLoop::serve_request()
{
    // No window yet (only if it could not be sent): nothing to read the
    // request from, but still answer so Linux does not wait
    if (shm_base()) {
        volatile ipc_message &msg = *static_cast<volatile ipc_message *>(shm_base());
        // At least 8 KiB - 8: shm_init() refuses windows below SHM_MIN_SIZE
        std::size_t capacity = shm_app_size() - IPC_HEADER_SIZE;
        std::uint32_t type = msg.message_type;
        const Entry *e;

        if (type == IPC_MSG_VERSION)
            reply_version(msg, capacity);
        else if (msg.message_size > capacity)
            reply_error(msg, IPC_ERR_BAD_SIZE, type);
        else if ((e = find(type)) != nullptr)
            e->handler(msg, capacity, e->ctx);
        else
            reply_error(msg, IPC_ERR_UNKNOWN_TYPE, type);
    }

    // The answer is the doorbell; ipi_send() orders the window writes first
    ipi_send_cmd(IPI_LINUX, IPI_MSG_DOORBELL);
}

} // namespace uscope
