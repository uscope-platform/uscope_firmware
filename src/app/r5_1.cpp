// R5_1 application: the foreground, driven by interrupts from the PL. Entry
// point, called from xil-crt0.S once the CPU, MPU, caches and C runtime are
// set up.
//
// The PL interrupt comes in on this core's FIQ: Vivado's "RPU legacy"
// nfiq1_lpd_rpu, straight to R5_1, bypassing the GICs (fiq.h). Put its
// handler, and the data it touches, in TCM (tcm.h), so it never waits on
// DDR. The event loop is the background, serving Linux's messages in between.
//
// Other PL interrupts can still come through the RPU GIC, as IDs 121-128
// (pl_ps_irq0[7:0]) and 136-143 (pl_ps_irq1[7:0]): gic_connect() routes one
// to this core only. pl_ps_irq0[0] (121) is ucube_lkm's.

#include "event_loop.hpp"
#include "fiq.h"
#include "gic.h"
#include "tcm.h"

int main()
{
    uscope::EventLoop loop;

    // The PL interrupt, on FIQ. The handler acknowledges the source in the
    // PL (nFIQ is a level: it must be released), e.g.
    //   fiq_connect(on_pl_event, &state);
    //   fiq_enable();

    // PL interrupts through the GIC, e.g. for pl_ps_irq0[1]:
    //   gic_init();
    //   gic_connect(122, on_adc_ready, &state, 0x40);
    //   gic_enable(122);
    // They fire once loop.run() enables IRQs.

    // One handler per message type for Linux's requests, e.g.
    //   loop.on_message(MSG_SET_GAIN, set_gain, &state);

    loop.run();
}
