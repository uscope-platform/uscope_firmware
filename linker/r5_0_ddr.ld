/*
 * Linker script for RPU core 0 (R5_0), split mode, with code and data in
 * DDR (R5_DDR=ON).
 *
 * The core's DDR carve-out is rproc0 in the device tree (uscope_r5_0.dtsi
 * in meta-uscope-k26): 8 MB at 0x09800000, reserved no-map and given to the
 * core as its remoteproc memory-region. DDR is the same address for the R5
 * and Linux, so remoteproc loads these segments in place.
 *
 * The carve-out is split in two 4 MB halves, each one MPU region (Init_MPU()):
 *   DDR_CODE  0x09800000  text and read-only data   read-only, executable
 *   DDR_DATA  0x09C00000  data and bss              read/write, never executed
 * Both are cached (write-back). What must not wait on DDR stays in TCM: the
 * vectors and boot code, the stacks, functions marked TCM_CODE and variables
 * marked TCM_DATA (tcm.h).
 */

MEMORY
{
    ATCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
    BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K - 12 - 32

    /* The crash record and the mailbox, read and written by Linux through
     * 0xFFE2FFD4 and 0xFFE2FFF4: see r5_0.ld */
    CRASH (rw) : ORIGIN = 0x00020000 + 64K - 12 - 32, LENGTH = 32
    MAILBOX (rw) : ORIGIN = 0x00020000 + 64K - 12, LENGTH = 12

    DDR_CODE (rx) : ORIGIN = 0x09800000, LENGTH = 4M
    DDR_DATA (rw) : ORIGIN = 0x09C00000, LENGTH = 4M
}

REGION_ALIAS("REGION_BOOT", ATCM);
REGION_ALIAS("REGION_CODE", DDR_CODE);
REGION_ALIAS("REGION_STACK", BTCM);
REGION_ALIAS("REGION_DATA", DDR_DATA);
REGION_ALIAS("REGION_CRASH", CRASH);
REGION_ALIAS("REGION_MAILBOX", MAILBOX);

/* For Init_MPU(): one MPU region per half */
__r5_ddr_code_start = ORIGIN(DDR_CODE);
__r5_ddr_code_size  = LENGTH(DDR_CODE);
__r5_ddr_data_start = ORIGIN(DDR_DATA);
__r5_ddr_data_size  = LENGTH(DDR_DATA);

INCLUDE r5_sections.ld
INCLUDE r5_ddr_checks.ld
