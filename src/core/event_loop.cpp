// event_loop.cpp - background event loop of an R5 core

#include "event_loop.hpp"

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
        wait_for_doorbell();
        handle_doorbell();
    }
}

void EventLoop::init()
{
    // Before the first doorbell: Linux only writes the mailbox once it has
    // the magic, and only in answer to the hello below
    shm_mailbox_init();

    gic_init();
    ipi_init();
    irq_enable();

    // Hello: Linux answers by announcing the shared memory window
    ipi_notify_linux();
}

// Sleep until Linux rings, without ever masking interrupts. The IPI interrupt
// handler records the doorbell and then executes sev, which sets this core's
// event register. If the doorbell lands between ipi_take() and wfe, the
// event register is already set and wfe returns at once; otherwise the core
// sleeps until the interrupt wakes it. A wake-up for any other reason (another
// interrupt, a sev from the other core) just goes round the loop again.
void EventLoop::wait_for_doorbell()
{
    while (!ipi_take())
        __asm__ volatile("wfe" ::: "memory");
}

void EventLoop::handle_doorbell()
{
    switch (shm_mailbox_check()) {
    case 1:     // Linux announced a new window
        if (window_handler_)
            window_handler_(shm_base(), shm_app_size(), window_ctx_);
        return;
    case -1:    // announced a window we cannot map: no request either
        return;
    default:    // a request
        break;
    }

    // No usable window yet (Linux rang before announcing one): nothing to
    // read the request from, but still answer so Linux does not wait
    if (request_call_ && shm_base() && shm_app_size() >= max_request_size)
        request_call_(request_handler_, shm_base(), request_ctx_);

    ipi_notify_linux();     // orders the answer before the doorbell
}

} // namespace uscope
