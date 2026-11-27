// R5 firmware entry point, called from xil-crt0.S once the CPU, MPU, caches
// and C runtime are set up.

#include "event_loop.hpp"

int main()
{
    uscope::EventLoop loop;

    // Application callbacks go here (see event_loop.hpp), e.g.
    //   loop.on_request(serve_request, &app_state);

    loop.run();
}
