/*
 * heartbeat.c - this core's sign of life, for the other core to read
 */

#include "heartbeat.h"

/* In its own section, placed just below the crash record by the linker script */
__attribute__((section(".heartbeat"), used))
volatile struct heartbeat heartbeat;

/* Not loaded and not in .bss: clear it before anything counts */
__attribute__((constructor)) static void heartbeat_init(void)
{
    heartbeat.magic = 0U;
    heartbeat.loop = 0U;
    heartbeat.irq = 0U;
}

void heartbeat_start(void)
{
    __asm__ volatile("dmb" ::: "memory");
    heartbeat.magic = HEARTBEAT_MAGIC;
}
