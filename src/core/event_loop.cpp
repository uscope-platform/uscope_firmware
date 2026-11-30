// event_loop.cpp - background event loop of an R5 core

#include "event_loop.hpp"

#include <cstdio>

#include "gic.h"
#include "ipi.h"
#include "shm.h"

namespace uscope {

void EventLoop::on_window(WindowHandler handler, void *ctx)
{
    window_handler_ = handler;
    window_ctx_ = ctx;
}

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
    irq_enable();
}

// Sleep until a message arrives, without ever masking interrupts. The IPI
// interrupt handler queues the message and then executes sev, which sets this
// core's event register. If the message lands between ipi_receive() and wfe,
// the event register is already set and wfe returns at once; otherwise the
// core sleeps until the interrupt wakes it. A wake-up for any other reason
// (another interrupt, a sev from the other core) just goes round the loop
// again.
void EventLoop::wait_for_message(ipi_msg &msg)
{
    while (!ipi_receive(IPI_LINUX, &msg))
        __asm__ volatile("wfe" ::: "memory");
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
        return;
    }

    if (window_handler_)
        window_handler_(shm_base(), shm_app_size(), window_ctx_);
}

void EventLoop::serve_request()
{
    // No usable window yet (Linux rang before announcing one): nothing to
    // read the request from, but still answer so Linux does not wait
    if (request_call_ && shm_base() && shm_app_size() >= max_request_size)
        request_call_(request_handler_, shm_base(), request_ctx_);

    // The answer is the doorbell; ipi_send() orders the window writes first
    ipi_send_cmd(IPI_LINUX, IPI_MSG_DOORBELL);
}

} // namespace uscope
