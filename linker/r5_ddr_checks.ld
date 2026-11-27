/*
 * Checks for the DDR linker scripts (r5_<core>_ddr.ld): an MPU region is a
 * power of two of at least 32 bytes, aligned to its own size.
 */

ASSERT(__r5_ddr_code_size >= 32 && (__r5_ddr_code_size & (__r5_ddr_code_size - 1)) == 0
       && (__r5_ddr_code_start & (__r5_ddr_code_size - 1)) == 0,
       "DDR_CODE must be a power of two, aligned to its size (one MPU region)")
ASSERT(__r5_ddr_data_size >= 32 && (__r5_ddr_data_size & (__r5_ddr_data_size - 1)) == 0
       && (__r5_ddr_data_start & (__r5_ddr_data_size - 1)) == 0,
       "DDR_DATA must be a power of two, aligned to its size (one MPU region)")
