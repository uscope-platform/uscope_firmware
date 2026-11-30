// R5 firmware entry point, called from xil-crt0.S once the CPU, MPU, caches
// and C runtime are set up.

#include "event_loop.hpp"

int main()
{
    uscope::EventLoop loop;

    // Optional: what a version request (type 0, IPC_MSG_VERSION) answers.
    // Without it, the loop answers with the git commit of this build.
    //   loop.set_version("my application 1.0");

    // One handler per message type goes here (see event_loop.hpp), e.g.
    //   loop.on_message(MSG_SET_GAIN, set_gain, &app_state);

    loop.run();
}
