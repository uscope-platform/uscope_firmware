// rtc.cpp - wall-clock time from the real time clock Linux keeps

#include "rtc.h"

#include "regs/rtc.hpp"

using namespace uscope::regs;

uint32_t rtc_seconds(void)
{
    // For a second after Linux sets the time, current_time still holds the
    // old one: Linux clears the seconds flag when it writes set_time_write,
    // and reads what it wrote (+1 s) until the flag is back. Same here.
    if (rtc::rtc->int_status.read().seconds)
        return rtc::rtc->current_time.read();
    return rtc::rtc->set_time_read.read() - 1;
}
