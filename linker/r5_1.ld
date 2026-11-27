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
    BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K - 12 - 32

    /*
     * 32 bytes below the mailbox: the crash record (src/runtime/panic.h),
     * readable from Linux at 0xFFEBFFD4 after a panic.
     */
    CRASH (rw) : ORIGIN = 0x00020000 + 64K - 12 - 32, LENGTH = 32

    /*
     * Last 12 bytes of BTCM: shared memory mailbox, written by ucube_lkm
     * through the global address 0xFFEBFFF4. Not part of any
     * loaded section: remoteproc only zeroes it when loading the image.
     */
    MAILBOX (rw) : ORIGIN = 0x00020000 + 64K - 12, LENGTH = 12
}

REGION_ALIAS("REGION_BOOT", ATCM);
REGION_ALIAS("REGION_CODE", ATCM);
REGION_ALIAS("REGION_STACK", BTCM);
REGION_ALIAS("REGION_DATA", BTCM);
REGION_ALIAS("REGION_CRASH", CRASH);
REGION_ALIAS("REGION_MAILBOX", MAILBOX);

INCLUDE r5_sections.ld
