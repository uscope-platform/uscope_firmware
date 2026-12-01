/*
 * Linker script for RPU core 1 (R5_1), split mode.
 *
 * Addresses are the core's local view of its own TCM, the same as on R5_0.
 * remoteproc maps them to R5_1's banks: ATCM 0xFFE90000, BTCM 0xFFEB0000
 * (global addresses).
 */

MEMORY
{
    ATCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
    BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K - 64

    /*
     * Last 64 bytes of BTCM: the heartbeat (src/runtime/heartbeat.h) at
     * 0xFFEBFFC0 and the crash record (src/runtime/panic.h), readable from
     * Linux at 0xFFEBFFE0 after a panic.
     */
    CRASH (rw) : ORIGIN = 0x00020000 + 64K - 64, LENGTH = 64
}

REGION_ALIAS("REGION_BOOT", ATCM);
REGION_ALIAS("REGION_CODE", ATCM);
REGION_ALIAS("REGION_STACK", BTCM);
REGION_ALIAS("REGION_DATA", BTCM);
REGION_ALIAS("REGION_CRASH", CRASH);

INCLUDE r5_sections.ld
