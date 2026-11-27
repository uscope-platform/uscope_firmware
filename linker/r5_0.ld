/*
 * Linker script for RPU core 0 (R5_0), split mode.
 *
 * Addresses are the core's local view of its own TCM. remoteproc maps them
 * to R5_0's banks: ATCM 0xFFE00000, BTCM 0xFFE20000 (global addresses).
 */

MEMORY
{
    ATCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
    BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K
}

REGION_ALIAS("REGION_CODE", ATCM);
REGION_ALIAS("REGION_DATA", BTCM);

INCLUDE r5_sections.ld
