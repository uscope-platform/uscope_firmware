/*
 * Section layout shared by the R5_0 and R5_1 linker scripts.
 *
 * Derived from the Vitis-generated Cortex-R5 lscript.ld:
 * Copyright (C) 2023 - 2025 Advanced Micro Devices, Inc. All Rights Reserved.
 * SPDX-License-Identifier: MIT
 *
 * The including script defines these memory regions:
 *   REGION_BOOT     vectors, boot code, TCM_CODE functions    (ATCM)
 *   REGION_CODE     text, read-only data                      (ATCM or DDR)
 *   REGION_STACK    all stacks (first), TCM_DATA variables    (BTCM)
 *   REGION_DATA     data, bss                                 (BTCM or DDR)
 *   REGION_CRASH    crash record, read by Linux after a panic (end of BTCM)
 *   REGION_MAILBOX  shared memory mailbox for Linux          (end of BTCM)
 * The TCM-only scripts (r5_<core>.ld) alias BOOT and CODE to ATCM, STACK and
 * DATA to BTCM; the DDR scripts (r5_<core>_ddr.ld, R5_DDR=ON) put CODE and
 * DATA in the two halves of the core's DDR carve-out.
 * Everything is loaded in place by remoteproc, so there is no load/run
 * address split and nothing is copied at startup.
 *
 * There is no heap: the firmware does not allocate at run time
 * (src/runtime/no_alloc.c).
 */

_STACK_SIZE            = DEFINED(_STACK_SIZE)            ? _STACK_SIZE            : 0x2000;
_ABORT_STACK_SIZE      = DEFINED(_ABORT_STACK_SIZE)      ? _ABORT_STACK_SIZE      : 1024;
_SUPERVISOR_STACK_SIZE = DEFINED(_SUPERVISOR_STACK_SIZE) ? _SUPERVISOR_STACK_SIZE : 2048;
_IRQ_STACK_SIZE        = DEFINED(_IRQ_STACK_SIZE)        ? _IRQ_STACK_SIZE        : 1024;
_FIQ_STACK_SIZE        = DEFINED(_FIQ_STACK_SIZE)        ? _FIQ_STACK_SIZE        : 1024;
_UNDEF_STACK_SIZE      = DEFINED(_UNDEF_STACK_SIZE)      ? _UNDEF_STACK_SIZE      : 1024;

/*
 * The R5 starts at its reset vector, address 0, which branches to _boot.
 * remoteproc hands the ELF entry point to the PMU firmware as the boot
 * address, and on ZynqMP anything but 0 is rejected as a DDR boot
 * ("failed to set RPU Boot address"): the entry must be the vector table.
 */
ENTRY(_vector_table)

SECTIONS
{
    /* ---- REGION_BOOT ------------------------------------------------- */

    /* Exception vectors must be at address 0 (LOVEC) */
    .vectors : {
        KEEP (*(.vectors))
        *(.boot)
    } > REGION_BOOT

    /* Written by Init_MPU() before the MPU is on: Mpu_Config */
    .bootdata : {
        *(.bootdata)
    } > REGION_BOOT

    /* Functions marked TCM_CODE (tcm.h): always in ATCM */
    .tcm_text : {
        *(.tcm_text)
        *(.tcm_text.*)
    } > REGION_BOOT

    /* ---- REGION_CODE ------------------------------------------------- */

    .text : {
        *(.text)
        *(.text.*)
        *(.gnu.linkonce.t.*)
        *(.plt)
        *(.gnu_warning)
        *(.glue_7)
        *(.glue_7t)
        *(.vfp11_veneer)
        *(.ARM.extab)
        *(.gnu.linkonce.armextab.*)
    } > REGION_CODE

    /*
     * Some toolchains pass --build-id by default. Without a place for the
     * note the linker puts it first, in front of the vectors.
     */
    .note.gnu.build-id : {
        KEEP (*(.note.gnu.build-id))
    } > REGION_CODE

    /* _init/_fini from crti.o/crtn.o, called by __libc_init_array */
    .init : {
        KEEP (*(.init))
    } > REGION_CODE

    .fini : {
        KEEP (*(.fini))
    } > REGION_CODE

    .rodata : {
        __rodata_start = .;
        *(.rodata)
        *(.rodata.*)
        *(.gnu.linkonce.r.*)
        __rodata_end = .;
    } > REGION_CODE

    .ARM.exidx : {
        __exidx_start = .;
        *(.ARM.exidx*)
        *(.gnu.linkonce.armexidix.*.*)
        __exidx_end = .;
    } > REGION_CODE

    .eh_frame : {
        KEEP (*(.eh_frame))
    } > REGION_CODE

    .preinit_array : {
        __preinit_array_start = .;
        KEEP (*(SORT(.preinit_array.*)))
        KEEP (*(.preinit_array))
        __preinit_array_end = .;
    } > REGION_CODE

    .init_array : {
        __init_array_start = .;
        KEEP (*(SORT(.init_array.*)))
        KEEP (*(.init_array))
        __init_array_end = .;
    } > REGION_CODE

    .fini_array : {
        __fini_array_start = .;
        KEEP (*(SORT(.fini_array.*)))
        KEEP (*(.fini_array))
        __fini_array_end = .;
    } > REGION_CODE

    /* ---- REGION_STACK ------------------------------------------------ */

    /*
     * Stacks grow down: each __*_stack symbol is the top of its stack.
     *
     * They come first in BTCM, with the System stack (main() and everything
     * it calls) lowest: its bottom, _stack_end, is the start of BTCM. Below it
     * is the unmapped hole between ATCM and BTCM (0x10000 - 0x1FFFF, see
     * Init_MPU()), so an overflowing System stack faults on its first write
     * past the bottom, whatever the size of the frame, and panic() reports a
     * stack overflow. Nothing else of the firmware's sits below the stacks to
     * be overwritten first.
     */
    .stack (NOLOAD) : {
        _stack_end = .;
        . += _STACK_SIZE;
        . = ALIGN(16);
        __stack = .;
        _irq_stack_end = .;
        . += _IRQ_STACK_SIZE;
        . = ALIGN(16);
        __irq_stack = .;
        _supervisor_stack_end = .;
        . += _SUPERVISOR_STACK_SIZE;
        . = ALIGN(16);
        __supervisor_stack = .;
        _abort_stack_end = .;
        . += _ABORT_STACK_SIZE;
        . = ALIGN(16);
        __abort_stack = .;
        _fiq_stack_end = .;
        . += _FIQ_STACK_SIZE;
        . = ALIGN(16);
        __fiq_stack = .;
        _undef_stack_end = .;
        . += _UNDEF_STACK_SIZE;
        . = ALIGN(16);
        __undef_stack = .;
    } > REGION_STACK

    /* Variables marked TCM_DATA (tcm.h): always in BTCM, loaded, not cleared */
    .tcm_data : {
        *(.tcm_data)
        *(.tcm_data.*)
    } > REGION_STACK

    /* ---- REGION_DATA ------------------------------------------------- */

    .data : {
        __data_start = .;
        *(.data)
        *(.data.*)
        *(.gnu.linkonce.d.*)
        *(.got)
        *(.got.plt)
        __data_end = .;
    } > REGION_DATA

    /* xil-crt0.S clears .sbss and .bss */
    .sbss (NOLOAD) : {
        __sbss_start = .;
        *(.sbss)
        *(.sbss.*)
        *(.gnu.linkonce.sb.*)
        __sbss_end = .;
    } > REGION_DATA

    .bss (NOLOAD) : {
        . = ALIGN(4);
        __bss_start__ = .;
        *(.bss)
        *(.bss.*)
        *(.gnu.linkonce.b.*)
        *(COMMON)
        . = ALIGN(4);
        __bss_end__ = .;
    } > REGION_DATA

    /* ---- REGION_CRASH ------------------------------------------------ */

    /*
     * Crash record (struct crash_record, src/runtime/panic.h), written by
     * panic() and read by Linux through the core's global TCM address. Not
     * loaded, not cleared by the startup code: panic_init() resets it.
     */
    .crash_record (NOLOAD) : {
        KEEP (*(.crash_record))
    } > REGION_CRASH

    /* ---- REGION_MAILBOX ---------------------------------------------- */

    /*
     * Shared memory mailbox (struct shm_mailbox, shm.c). Written by Linux
     * through the core's global TCM address. It has no file contents (remoteproc
     * zeroes it on load) and the startup code does not clear it: the firmware
     * initialises it itself, in shm_mailbox_init().
     */
    .shm_mailbox (NOLOAD) : {
        KEEP (*(.shm_mailbox))
    } > REGION_MAILBOX

    /DISCARD/ : {
        *(.note.GNU-stack)
        *(.gnu_debuglink)
    }
}

/* ucube_lkm writes the mailbox at BTCM offset 0xFFF4: keep both sides in step */
ASSERT(ADDR(.shm_mailbox) == 0x2FFF4 && SIZEOF(.shm_mailbox) == 12,
       "the shm mailbox must be the last 12 bytes of BTCM (0x2FFF4)")

/* The R5 takes exceptions at address 0 (LOVEC): nothing may come first */
ASSERT(_vector_table == ORIGIN(REGION_BOOT) && ORIGIN(REGION_BOOT) == 0,
       "the vector table must be at address 0")

/* Linux reads the crash record at BTCM offset 0xFFD4: keep both sides in step */
ASSERT(ADDR(.crash_record) == 0x2FFD4 && SIZEOF(.crash_record) == 32,
       "the crash record must be the 32 bytes below the mailbox (0x2FFD4)")

/* The System stack must start at the bottom of BTCM: the unmapped hole below is its guard */
ASSERT(_stack_end == ORIGIN(REGION_STACK),
       "the System stack must be the first thing in BTCM")
