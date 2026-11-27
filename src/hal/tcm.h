// Placement in tightly coupled memory.
//
// With R5_DDR=ON the firmware's code and data go to the core's DDR carve-out,
// cached but slower than TCM on a cache miss. Mark what must not wait on DDR
// (interrupt handlers, the control loop, the data it touches every period):
//
//   TCM_CODE void control_step(void) { ... }
//   TCM_DATA static int32_t samples[256];
//
// TCM_CODE functions go to ATCM, TCM_DATA variables to BTCM after the stacks.
// TCM_DATA variables are loaded from the ELF file (zeros unless initialised)
// and are not cleared again at startup. In the TCM-only build (the default)
// everything is in TCM anyway and the marks change nothing.

#ifndef TCM_H
#define TCM_H

#define TCM_CODE __attribute__((section(".tcm_text")))
#define TCM_DATA __attribute__((section(".tcm_data")))

#endif // TCM_H
