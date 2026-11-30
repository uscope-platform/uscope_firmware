/*
 * Linker script for RPU core 0 (R5_0), split mode.
 *
 * Addresses are the core's local view of its own TCM. remoteproc maps them
 * to R5_0's banks: ATCM 0xFFE00000, BTCM 0xFFE20000 (global addresses).
 */

MEMORY
{
    ATCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
    BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K - 32

    /*
     * Last 32 bytes of BTCM: the crash record (src/runtime/panic.h),
     * readable from Linux at 0xFFE2FFE0 after a panic.
     */
    CRASH (rw) : ORIGIN = 0x00020000 + 64K - 32, LENGTH = 32
}

REGION_ALIAS("REGION_BOOT", ATCM);
REGION_ALIAS("REGION_CODE", ATCM);
REGION_ALIAS("REGION_STACK", BTCM);
REGION_ALIAS("REGION_DATA", BTCM);
REGION_ALIAS("REGION_CRASH", CRASH);

INCLUDE r5_sections.ld
