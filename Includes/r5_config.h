/*
 * r5_config.h - build configuration for the R5 startup code
 *
 * Hand-written replacement for the files Vitis/lopper generate from the
 * system device tree (xparameters.h, bspconfig.h, xmem_config.h,
 * xcortexr5_config.h). Only the macros the startup code actually tests are
 * defined here; everything else it checks belongs to other CPUs or to optional
 * BSP features and is left undefined on purpose.
 */

#ifndef R5_CONFIG_H
#define R5_CONFIG_H

/*
 * 0: lockstep fault-log setup in boot.S is allowed to run (it still only
 * acts when the RPU is in lockstep, booted from a non-JTAG mode).
 */
#define LOCKSTEP_MODE_DEBUG     0

/*
 * Bit 0 set: the R5 may touch the RPU control registers in the LPD
 * (RPU_GLBL_CNTL, RPU_n_CFG, RPU_n_PWRCTL). That enables, in boot.S, the
 * lockstep fault-log setup and clearing VINITHI, and in xil-crt0.S, skipping
 * the .bss clear on a warm reset.
 *
 * 0: the R5 leaves those registers to Linux/remoteproc and the PMU, which
 * already set the vector base for a TCM boot, and .bss is always cleared.
 */
#define PROCESSOR_ACCESS_VALUE  0

/*
 * DDR as seen by the R5, used by Init_MPU() for its cacheable normal-memory
 * region (values from the Vitis-generated xmem_config.h). Leaving these
 * undefined maps only the TCM.
 * TODO: this covers all of Linux's DDR; narrow it to the R5's own region and
 * give the shared memory a non-cacheable region.
 */
#define XPAR_PSU_R5_DDR_0_LOW_ADDR   0x00100000U
#define XPAR_PSU_R5_DDR_0_HIGH_ADDR  0x7FFFFFFFU

#endif /* R5_CONFIG_H */
