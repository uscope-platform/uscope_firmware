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

// Sleep until Linux rings. The check runs with IRQs masked, so a doorbell
// cannot slip in between the check and the wfi; wfi still wakes up on a
// pending interrupt while IRQs are masked, and unmasking lets it be taken.
void EventLoop::wait_for_doorbell()
{
    irq_disable();
    while (!ipi_take()) {
        __asm__ volatile("wfi");
        irq_enable();
        irq_disable();
    }
    irq_enable();
}

void EventLoop::handle_doorbell()
{
    switch (shm_mailbox_check()) {
    case 1:     // Linux announced a new window
        if (window_handler_)
            window_handler_(shm_base(), shm_size(), window_ctx_);
        return;
    case -1:    // announced a window we cannot map: no request either
        return;
    default:    // a request
        break;
    }

    // No usable window yet (Linux rang before announcing one): nothing to
    // read the request from, but still answer so Linux does not wait
    if (request_call_ && shm_base() && shm_size() >= min_window_size)
        request_call_(request_handler_, shm_base(), request_ctx_);

    ipi_notify_linux();     // orders the answer before the doorbell
}

} // namespace uscope
