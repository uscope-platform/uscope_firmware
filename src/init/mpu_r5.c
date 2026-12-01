/******************************************************************************
* Copyright (C) 2014 - 2022 Xilinx, Inc.  All rights reserved.
* Copyright (C) 2022 - 2026 Advanced Micro Devices, Inc. All Rights Reserved.
* SPDX-License-Identifier: MIT
******************************************************************************/

/*****************************************************************************/
/**
* @file mpu_r5.c
*
* This file contains initial configuration of the MPU.
*
* <pre>
* MODIFICATION HISTORY:
*
* Ver   Who  Date     Changes
* ----- ---- -------- ---------------------------------------------------
* 5.00 	pkp  02/20/14 First release
* 5.04	pkp  12/18/15 Updated MPU initialization as per the proper address map
* 6.00  pkp  06/27/16 moving the Init_MPU code to .boot section since it is a
*                     part of processor boot process
* 6.2   mus  01/27/17 Updated to support IAR compiler
* 7.1   mus  09/11/19 Added warning message if DDR size is not in power of 2.
*                     Fix for CR#1038577.
* 7.2   asa  04/08/20 Fix warning in the function Init_MPU.
* 7.5   mus  01/13/21 Removed redundant declaration for Mpu_Config,
*                     declaration is present in xil_mpu.h.
* 7.5   asa  03/07/21 Ensure that Update_MpuConfig_Array stays in .boot section
*                     as it is used only during bootup.
*                     Add function header to Init_MPU function.
* 7.7   mus  11/17/21 Existing Init_MPU logic assumes that DDR would be always
*                     mapped at 0x0 location. This logic would not work
*                     in typical isolation use cases where actual DDR size
*                     could be 2 GB (0x0 - 0x7FFF_FFFF), but part of DDR
*                     that is mapped to DDR could start from
*                     1 GB (0x4000_0000). Updated Init_MPU function to fix
*                     said use case. It fixes CR#1113181.
* 7.7   mus  11/26/21 Updated Init_MPU to remove xil_printf, and set up the
*                     variables required for printing warning. New function
*                     Print_DDRSize_Warning has been introduced to print warnings.
*                     It will be called from boot code after MPU enablement to
*                     ensure the correct behavior. It fixes CR#1116431.
* 7.7   mus  02/23/22 Updated Print_DDRSize_Warning function to use xdbg_printf
*                     instead of xil_printf, so that warning would be printed
*                     only when DEBUG is enabled. It fixes CR#1123028.
* 7.7   dp   03/08/22 Update Init_MPU and Print_DDRSize_Warning to use latest
*                     DDR macros that will contain lowest DDR base address and
*                     highest DDR address. It fixes CR#1118988
* 8.0   dp   03/31/22 Fix compilation warning in Print_DDRSize_Warning().
*                     Fixes CR#1124773.
* 9.0   ml   03/03/23 Add description and remove comments to fix doxygen warnings.
* 9.0   ml   09/14/23 Updated Regnum argument data type from s32 to u32 in Xil_setattribute
*                     API prototype to fix MISRA-C violations for Rule 10.3.
* 9.0   ml   09/13/23 Replaced numerical types (int) with proper typedefs(s32) to
*                     fix MISRA-C violations for Rule 4.6
* 9.0   ml   09/13/23 Assigned proper suffix to integer constants to fix MISRA-C
*                     violations for Rule 7.2 and 10.4
* 9.0   ml   09/13/23 Added parenthensis on sub-expression to fix MISRA-C
*                     violations for Rule 12.1
* 9.4   ml   07/24/25 Fixed GCC warnings
* 9.6   ml   10/01/26 Fix doxygen 1.15.0 and compliance checker warnings
* </pre>
*
* @note
*
* None.
*
******************************************************************************/
/***************************** Include Files *********************************/

#include "xil_types.h"
#include "xil_printf.h"
#include "xreg_cortexr5.h"
#include "xil_mpu.h"
#include "xpseudo_asm.h"
#include "r5_config.h"
#include "xdebug.h"

/***************** Macros (Inline Functions) Definitions *********************/

/**************************** Type Definitions *******************************/

/************************** Constant Definitions *****************************/

/************************** Variable Definitions *****************************/
#ifdef	XPAR_PSU_R5_DDR_0_LOW_ADDR
static const struct {
	u64 size;
	u32 encoding;
} region_size[] = {
	{ 0x20U, REGION_32B },
	{ 0x40U, REGION_64B },
	{ 0x80U, REGION_128B },
	{ 0x100U, REGION_256B },
	{ 0x200U, REGION_512B },
	{ 0x400U, REGION_1K },
	{ 0x800U, REGION_2K },
	{ 0x1000U, REGION_4K },
	{ 0x2000U, REGION_8K },
	{ 0x4000U, REGION_16K },
	{ 0x8000U, REGION_32K },
	{ 0x10000U, REGION_64K },
	{ 0x20000U, REGION_128K },
	{ 0x40000U, REGION_256K },
	{ 0x80000U, REGION_512K },
	{ 0x100000U, REGION_1M },
	{ 0x200000U, REGION_2M },
	{ 0x400000U, REGION_4M },
	{ 0x800000U, REGION_8M },
	{ 0x1000000U, REGION_16M },
	{ 0x2000000U, REGION_32M },
	{ 0x4000000U, REGION_64M },
	{ 0x8000000U, REGION_128M },
	{ 0x10000000U, REGION_256M },
	{ 0x20000000U, REGION_512M },
	{ 0x40000000U, REGION_1G },
	{ 0x80000000U, REGION_2G },
	{ 0x100000000U, REGION_4G },
};
#endif

#ifdef	XPAR_PSU_R5_DDR_0_LOW_ADDR
#if defined (__GNUC__)
static u32 DDRSizeWarning  __attribute__((section(".bootdata")));
static u32 DDRSizeIndex __attribute__((section(".bootdata")));
#elif defined (__ICCARM__)
#pragma default_function_attributes = @ ".bootdata"
static u32 DDRSizeWarning;
static u32 DDRSizeIndex;
#endif
#endif

/* uScope: the two halves of a core's DDR carve-out, defined by its linker
 * script if it has one (r5_<core>_ddr.ld, R5_DDR=ON) */
extern char __r5_ddr_code_start[] __attribute__((weak));
extern char __r5_ddr_code_size[] __attribute__((weak));
extern char __r5_ddr_data_start[] __attribute__((weak));
extern char __r5_ddr_data_size[] __attribute__((weak));

/************************** Function Prototypes ******************************/
#if defined (__GNUC__)
void Init_MPU(void) __attribute__((__section__(".boot")));
void Print_DDRSize_Warning(void) __attribute__((__section__(".boot")));
static void Xil_SetAttribute(u32 addr, u32 reg_size, u32 reg_num, u32 attrib) __attribute__((__section__(".boot")));
static void Xil_DisableMPURegions(void) __attribute__((__section__(".boot")));
static void Map_DDR_Region(u32 base, u32 size, u32 *RegNum, u32 attrib) __attribute__((__section__(".boot")));
static inline void Update_MpuConfig_Array(u32 Addr, u32 RegSize, u32 RegNum,
		u32 Attrib) __attribute__((__section__(".boot")));
#elif defined (__ICCARM__)
#pragma default_function_attributes = @ ".boot"
void Init_MPU(void);
void Print_DDRSize_Warning(void);
static void Xil_SetAttribute(u32 addr, u32 reg_size, u32 reg_num, u32 attrib);
static void Xil_DisableMPURegions(void);
#endif

/*****************************************************************************/
/**
*
* Initialize MPU for a given address map and Enabled the background Region in
* MPU with default memory attributes for rest of address range for Cortex R5
* processor.
*

******************************************************************************/
static inline void Update_MpuConfig_Array(u32 Addr, u32 RegSize, u32 RegNum,
		u32 Attrib)
{
	Mpu_Config[RegNum].RegionStatus = MPU_REG_ENABLED;
	Mpu_Config[RegNum].BaseAddress = Addr;
	Mpu_Config[RegNum].Size = RegSize;
	Mpu_Config[RegNum].Attribute = Attrib;
}

/*****************************************************************************/
/**
*
* Initialize MPU for during boot up with predefined region attributes.
*

******************************************************************************/
void Init_MPU(void)
{
	/*
	 * uScope: map only what the firmware uses. The BSP's table mapped all of
	 * DDR_LOW as normal read/write memory, plus OCM, QSPI, PCIe and CoreSight:
	 * a runaway R5 (an overflowing stack, a wild pointer) could then corrupt
	 * Linux's memory or the secure firmware in OCM. Everything not mapped here
	 * faults (the background region is disabled, SCTLR.BR = 0), so such an
	 * access becomes a data or prefetch abort, caught by panic().
	 *
	 * Higher region numbers win where regions overlap. Regions added later at
	 * run time (the shared memory window) take the next free numbers.
	 */
	u32 RegNum = 0U;

	Xil_DisableMPURegions();

	/* The core's own TCM, exactly: ATCM (code) and BTCM (data, stacks). The
	 * holes around them (0x10000-0x1FFFF, 0x30000-...) would reach DDR. */
	Xil_SetAttribute(0x00000000U, REGION_64K, RegNum, NORM_NSHARED_WB_WA | PRIV_RW_USER_RW);
	Update_MpuConfig_Array(0x00000000U, REGION_64K, RegNum, NORM_NSHARED_WB_WA | PRIV_RW_USER_RW);
	RegNum++;
	Xil_SetAttribute(0x00020000U, REGION_64K, RegNum,
			 NORM_NSHARED_WB_WA | PRIV_RW_USER_RW | EXECUTE_NEVER);
	Update_MpuConfig_Array(0x00020000U, REGION_64K, RegNum,
			       NORM_NSHARED_WB_WA | PRIV_RW_USER_RW | EXECUTE_NEVER);
	RegNum++;

	/* PL: LPD-PL (512 MB), FPD-PL HPM0 and HPM1 (256 MB each) */
	Xil_SetAttribute(0x80000000U, REGION_1G, RegNum,
			 STRONG_ORDERD_SHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	Update_MpuConfig_Array(0x80000000U, REGION_1G, RegNum,
			       STRONG_ORDERD_SHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	RegNum++;

	/* Peripherals: the RPU GIC, FPD, upper and lower LPD (IPI, timers, CAN...) */
	Xil_SetAttribute(0xF9000000U, REGION_1M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	Update_MpuConfig_Array(0xF9000000U, REGION_1M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	RegNum++;
	Xil_SetAttribute(0xFD000000U, REGION_16M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	Update_MpuConfig_Array(0xFD000000U, REGION_16M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	RegNum++;
	Xil_SetAttribute(0xFE000000U, REGION_16M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	Update_MpuConfig_Array(0xFE000000U, REGION_16M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	RegNum++;
	Xil_SetAttribute(0xFF000000U, REGION_16M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	Update_MpuConfig_Array(0xFF000000U, REGION_16M, RegNum, DEVICE_NONSHARED | PRIV_RW_USER_RW | EXECUTE_NEVER);
	RegNum++;

	/* Inside the lower LPD: both RPU cores' TCM through their global
	 * addresses, read-only (R5_0 reads R5_1's heartbeat there; a wild write
	 * into the other core still faults), and OCM, where the secure firmware
	 * (ATF) runs, kept out of */
	Xil_SetAttribute(0xFFE00000U, REGION_1M, RegNum,
			 DEVICE_NONSHARED | PRIV_RO_USER_RO | EXECUTE_NEVER);
	Update_MpuConfig_Array(0xFFE00000U, REGION_1M, RegNum,
			       DEVICE_NONSHARED | PRIV_RO_USER_RO | EXECUTE_NEVER);
	RegNum++;
	Xil_SetAttribute(0xFFFC0000U, REGION_256K, RegNum, NO_ACCESS | EXECUTE_NEVER);
	Update_MpuConfig_Array(0xFFFC0000U, REGION_256K, RegNum, NO_ACCESS | EXECUTE_NEVER);
	RegNum++;

	/*
	 * The core's own DDR carve-out (a reserved-memory region given to it as
	 * remoteproc memory-region), only if its linker script defines one
	 * (R5_DDR=ON). Private to the core, so cached. Its code half is
	 * read-only, so a wild write cannot corrupt the program; its data half
	 * is never executed.
	 */
	Map_DDR_Region((u32)(UINTPTR)__r5_ddr_code_start, (u32)(UINTPTR)__r5_ddr_code_size,
		       &RegNum, NORM_NSHARED_WB_WA | PRIV_RO_USER_RO);
	Map_DDR_Region((u32)(UINTPTR)__r5_ddr_data_start, (u32)(UINTPTR)__r5_ddr_data_size,
		       &RegNum, NORM_NSHARED_WB_WA | PRIV_RW_USER_RW | EXECUTE_NEVER);
}

/*****************************************************************************/
/**
*
* uScope: map one part of the core's DDR carve-out with the next MPU region.
* Skipped if the linker script does not define it (size 0). A region is a
* power of two of at least 32 bytes, aligned to its size, which the DDR linker
* scripts assert.
*
******************************************************************************/
static void Map_DDR_Region(u32 base, u32 size, u32 *RegNum, u32 attrib)
{
	if (size >= 32U && (size & (size - 1U)) == 0U && (base & (size - 1U)) == 0U) {
		/* REGION_<size> encodes log2(size) - 1 */
		u32 encoding = (u32)__builtin_ctz(size) - 1U;

		Xil_SetAttribute(base, encoding, *RegNum, attrib);
		Update_MpuConfig_Array(base, encoding, *RegNum, attrib);
		(*RegNum)++;
	}
}

/*****************************************************************************/
/**
*
* Print warning on console if DDR size mapped to given CortexR5 core is not in
* power of 2.
*

******************************************************************************/
void Print_DDRSize_Warning(void)
{
#ifdef XPAR_PSU_R5_DDR_0_LOW_ADDR
	if (1U == DDRSizeWarning) {
		xdbg_printf(XDBG_DEBUG_GENERAL, "WARNING: DDR size mapped to Cortexr5 processor is not \
		in power of 2. As processor allocates MPU regions size \
            in power of 2, address range %llx to %x has been \
            incorrectly mapped as normal memory \n", \
			    region_size[DDRSizeIndex].size - 1, ((u32)XPAR_PSU_R5_DDR_0_HIGH_ADDR + 1));
	}
#endif

}

/*****************************************************************************/
/**
*
* Set the memory attributes for a section of memory with starting address addr
* of the region size defined by reg_size having attributes attrib of region number
* reg_num
*
* @param[in]	addr is the address for which attributes are to be set.
* @param[in]	attrib specifies the attributes for that memory region.
* @param[in]	reg_size specifies the size for that memory region.
* @param[in]	reg_num specifies the number for that memory region.

******************************************************************************/
static void Xil_SetAttribute(u32 addr, u32 reg_size, u32 reg_num, u32 attrib)
{
	u32 Local_reg_size = reg_size;

	Local_reg_size = Local_reg_size << 1U;
	Local_reg_size |= REGION_EN;
	dsb();
	mtcp(XREG_CP15_MPU_MEMORY_REG_NUMBER, reg_num);
	isb();
	mtcp(XREG_CP15_MPU_REG_BASEADDR, addr); 		/**< Set base address of a region */
	mtcp(XREG_CP15_MPU_REG_ACCESS_CTRL, attrib); 	/**< Set the control attribute */
	mtcp(XREG_CP15_MPU_REG_SIZE_EN, Local_reg_size);	/**< set the region size and enable it*/
	dsb();
	isb();						/**< synchronize context on this processor */
}

/*****************************************************************************/
/**
*
* Disable all the MPU regions if any of them is enabled
*

******************************************************************************/
static void Xil_DisableMPURegions(void)
{
	u32 Temp = 0U;
	u32 Index = 0U;
	for (Index = 0; Index <= 15U; Index++) {
		mtcp(XREG_CP15_MPU_MEMORY_REG_NUMBER, Index);
#if defined (__GNUC__)
		Temp = mfcp(XREG_CP15_MPU_REG_SIZE_EN);
#elif defined (__ICCARM__)
		mfcp(XREG_CP15_MPU_REG_SIZE_EN, Temp);
#endif
		Temp &= (~REGION_EN);
		dsb();
		mtcp(XREG_CP15_MPU_REG_SIZE_EN, Temp);
		dsb();
		isb();
	}

}

#if defined (__ICCARM__)
#pragma default_function_attributes =
#endif
