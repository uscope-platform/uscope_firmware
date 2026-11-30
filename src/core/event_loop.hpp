// event_loop.hpp - background event loop of an R5 core
//
// Owns the plumbing between this core and Linux: interrupt controller, IPI
// messages, and the shared memory window Linux announces through them. main() creates
// one, registers the application's callbacks and calls run(), which never
// returns:
//
//     struct Request { std::uint32_t in; std::uint32_t out; };
//
//     void serve(volatile Request &req, void *ctx) { req.out = req.in + 1; }
//
//     int main()
//     {
//         uscope::EventLoop loop;
//         loop.on_request(serve);
//         loop.run();
//     }
//
// A request handler gets the start of the shared memory window's application
// area as the message type it declares; the loop only calls it once a window
// is mapped, and checks at compile time that the type fits in the smallest
// application area. Linux is answered with a doorbell message when the
// handler returns.
//
// IPI messages (ipi.h) are the management channel: Linux pushing the window,
// and the doorbell saying a request is in the window.
// The application's own data only ever goes through the window.
//
// Callbacks are plain function pointers with a context pointer for the
// application's state: no heap. They run in the loop, not in interrupt
// context, so they may take their time.

#ifndef USCOPE_EVENT_LOOP_HPP
#define USCOPE_EVENT_LOOP_HPP

#include <cstddef>
#include <cstdint>

#include "ipi.h"
#include "shm.h"

namespace uscope {

class EventLoop {
public:
    // Largest request type: the application area of the smallest window
    // (SHM_MIN_SIZE, 16 KiB, minus the 8 KiB log area)
    static constexpr std::size_t max_request_size = SHM_MIN_SIZE - SHM_LOG_SIZE;

    // A new shared memory window was mapped: at boot, and again after a
    // ucube_lkm reload, which allocates a new one. `window` and `size` are
    // its application area.
    using WindowHandler = void (*)(volatile void *window, std::size_t size, void *ctx);

    EventLoop() = default;
    EventLoop(const EventLoop &) = delete;
    EventLoop &operator=(const EventLoop &) = delete;

    // A request from Linux: it sent a doorbell message and left a Msg at the start of the shared
    // memory window's application area. Register before run(); a later call
    // replaces the handler.
    template <typename Msg>
    void on_request(void (*handler)(volatile Msg &msg, void *ctx), void *ctx = nullptr)
    {
        static_assert(sizeof(Msg) <= max_request_size,
                      "the request type does not fit in the smallest shared memory window");
        request_call_ = &call_request<Msg>;
        request_handler_ = reinterpret_cast<void (*)()>(handler);
        request_ctx_ = ctx;
    }

    void on_window(WindowHandler handler, void *ctx = nullptr);

    // Set up the hardware and serve events forever
    [[noreturn]] void run();

private:
    // Calls a request handler of any message type, through a generic pointer
    using RequestCall = void (*)(void (*handler)(), volatile void *window, void *ctx);

    template <typename Msg>
    static void call_request(void (*handler)(), volatile void *window, void *ctx)
    {
        reinterpret_cast<void (*)(volatile Msg &, void *)>(handler)(
            *static_cast<volatile Msg *>(window), ctx);
    }

    void init();
    void wait_for_message(ipi_msg &msg);
    void handle_message(const ipi_msg &msg);
    void map_window(std::uint32_t addr, std::uint32_t size);
    void serve_request();

    RequestCall request_call_ = nullptr;
    void (*request_handler_)() = nullptr;
    void *request_ctx_ = nullptr;
    WindowHandler window_handler_ = nullptr;
    void *window_ctx_ = nullptr;
};

} // namespace uscope

#endif // USCOPE_EVENT_LOOP_HPP
