// R5_1 application: the foreground, driven by interrupts from the PL. Entry
// point, called from xil-crt0.S once the CPU, MPU, caches and C runtime are
// set up.
//
// The PL's interrupts reach the RPU GIC as IDs 121-128 (pl_ps_irq0[7:0]) and
// 136-143 (pl_ps_irq1[7:0]). gic_connect() routes one to this core only; put
// its handler, and the data it touches, in TCM (tcm.h), so it never waits on
// DDR. The event loop is the background, serving Linux's messages in between.

#include "event_loop.hpp"
#include "gic.h"
#include "tcm.h"

int main()
{
    uscope::EventLoop loop;

    // PL interrupt handlers, e.g. for pl_ps_irq0[0]:
    //   gic_init();
    //   gic_connect(121, on_adc_ready, &state, 0x40);
    //   gic_enable(121);
    // They fire once loop.run() enables IRQs.

    // One handler per message type for Linux's requests, e.g.
    //   loop.on_message(MSG_SET_GAIN, set_gain, &state);

    loop.run();
}
