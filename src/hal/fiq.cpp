// fiq.cpp - the core's FIQ, for an interrupt straight from the PL

#include "fiq.h"

#include "xil_exception.h"

void fiq_connect(fiq_handler_t handler, void *ctx)
{
    // The BSP's FIQ entry (FIQHandler, FIQInterrupt) calls this table entry
    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_FIQ_INT, handler, ctx);
}
