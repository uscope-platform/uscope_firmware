Startup
=======

Where the code comes from
-------------------------

The code that brings a core from reset to ``main()`` (``src/init`` and most of
``Includes``) is AMD's **standalone BSP**, version 9.6, from the
``embeddedsw`` sources shipped with Vitis 2026.2
(``lib/bsp/standalone_v9_6/src``). It is MIT licensed; the copied files keep
their headers.

It was taken rather than rewritten because the exact sequence of system
register writes, the ordering of cache invalidation against MPU enable, and
the errata workarounds are the valuable part, and AMD has already debugged
them on this silicon.

.. list-table:: Files taken from the BSP
   :header-rows: 1
   :widths: 35 65

   * - File (``src/init``)
     - Purpose
   * - ``boot.S``
     - Reset handler ``_boot``: stacks, FPU, caches, MPU, then ``_startup``.
   * - ``xil-crt0.S``
     - ``_startup``: CPU registers, ``.bss``, C/C++ runtime, ``main()``.
   * - ``cpu_init.S``
     - ``__cpu_init``: fault registers, performance counter.
   * - ``asm_vectors.S``
     - The exception vector table and the assembly exception entries.
   * - ``vectors.c``
     - The C side of the exception entries, dispatching through
       ``XExc_VectorTable``.
   * - ``xil_exception.c``
     - ``XExc_VectorTable``, its default handlers and
       ``Xil_ExceptionRegisterHandler()``.
   * - ``mpu_r5.c``
     - ``Init_MPU()``: the MPU region table for the ZynqMP memory map.
   * - ``xil_mpu_r5.c``
     - MPU region management at run time (``Xil_SetMPURegionByRegNum()``
       and friends), used by the shared memory driver.
   * - ``xil_cache.c``
     - Cache maintenance by range (``Xil_DCacheFlushRange()`` and friends).

The headers in ``Includes`` are exactly the ones these files include, found by
following their ``#include`` lines, except that ``xil_mpu_r5.h`` is saved as
``xil_mpu.h`` (the BSP's build does the same rename). A few includes are left
unresolved on purpose: ``mb_interface.h``, ``riscv_interface.h``,
``xen_console.h`` and the armclang/IAR assembler headers are only included in
branches for other CPUs and compilers.

Configuring the BSP by hand
---------------------------

In a Vitis project, the BSP is configured by files generated from the
hardware design, through *lopper* and the *system device tree* (SDT). That
suits a project that follows the hardware design closely; this firmware only
needs four settings, so it uses the BSP's other configuration path, plain
preprocessor macros, and sets them by hand. The generated files are:

* ``xparameters.h``, about 1400 lines of addresses and frequencies of every
  peripheral in the design;
* ``bspconfig.h``, ``xmem_config.h``: BSP options and the memory map;
* ``xcortexr5.h``, ``xcortexr5_config.h`` and ``xcortexr5_g.c``: a
  configuration table, ``XCortexr5_ConfigTable``, read at run time;
* a ``.drvcfg_sec`` section in the linker script to hold such tables.

Switching the copied sources to the macro path took four steps:

1. Every ``#ifdef SDT`` / ``#ifndef SDT`` / ``#if defined(SDT)`` branch in the
   sources was resolved as "``SDT`` undefined": the SDT branch deleted, the
   other branch kept. Two compound conditions in ``boot.S`` were rewritten by
   hand with ``defined(SDT)`` as false:

   .. code-block:: c

      /* before */
      #if ( (LOCKSTEP_MODE_DEBUG == 0) && ((defined (SDT) || (PROCESSOR_ACCESS_VALUE & RPU_TZ_MASK))))
      #if (defined(SDT)|| (! defined(SDT) && (PROCESSOR_ACCESS_VALUE & RPU_TZ_MASK)))
      /* after */
      #if ((LOCKSTEP_MODE_DEBUG == 0) && (PROCESSOR_ACCESS_VALUE & RPU_TZ_MASK))
      #if (PROCESSOR_ACCESS_VALUE & RPU_TZ_MASK)

2. The generated files were deleted: ``xparameters.h``, ``bspconfig.h``,
   ``xmem_config.h``, ``xcortexr5.h``, ``xcortexr5_config.h``,
   ``xcortexr5_g.c``, and ``xparameters_ps.h``, which nothing included any
   more.
3. Every ``#include "xparameters.h"`` and ``#include "bspconfig.h"`` now
   includes ``r5_config.h`` instead.
4. The ``.drvcfg_sec`` section is not in the linker scripts.

As a side effect this removed an upstream bug. In the SDT flow, ``boot.S``
and ``xil-crt0.S`` decide whether the core may touch the RPU control registers
with

.. code-block:: text

   ldr  r0, =XCortexr5_ConfigTable
   ands r0, r0, #RPU_TZ_MASK

which tests bit 0 of the table's *address*, always 0 for an aligned table,
rather than of the access value stored in it.

``r5_config.h``
~~~~~~~~~~~~~~~

The hand-written replacement defines the only four macros the remaining code
tests; everything else it checks belongs to other CPUs or optional BSP
features and stays undefined.

.. list-table::
   :header-rows: 1
   :widths: 35 15 50

   * - Macro
     - Value
     - Effect
   * - ``LOCKSTEP_MODE_DEBUG``
     - ``0``
     - Lets ``boot.S`` consider the lockstep fault-log setup (the Vitis build
       passed the same value on the command line). It only matters together
       with ``PROCESSOR_ACCESS_VALUE``.
   * - ``PROCESSOR_ACCESS_VALUE``
     - ``0``
     - Bit 0 clear: the core does **not** touch the RPU control registers in
       the low-power domain (``RPU_GLBL_CNTL``, ``RPU_n_CFG``,
       ``RPU_n_PWRCTL``). See below.
   * - ``XPAR_PSU_R5_DDR_0_LOW_ADDR``
     - ``0x00100000``
     - Start of DDR for ``Init_MPU()``.
   * - ``XPAR_PSU_R5_DDR_0_HIGH_ADDR``
     - ``0x7FFFFFFF``
     - End of DDR for ``Init_MPU()``: all of DDR_LOW, the only DDR the R5 can
       address.

With bit 0 of ``PROCESSOR_ACCESS_VALUE`` set, the BSP would:

* in ``boot.S``, if the RPU is in lockstep and was not booted over JTAG, set
  two bits in the low-power domain's debug reset register and enable the
  RPU's fault log in ``RPU_ERR_INJ``;
* in ``boot.S``, clear ``VINITHI`` in ``RPU_<n>_CFG``, selecting the low
  exception vectors for the next reset;
* in ``xil-crt0.S``, skip clearing ``.bss`` when ``RPU_<n>_PWRCTL`` says the
  core came out of a warm reset.

None of that is wanted under remoteproc. Linux and the platform management
firmware own those registers and configure the vectors for a TCM boot
themselves. And skipping the ``.bss`` clear on a remoteproc stop/start would
leave the previous run's variables in place. With the bit clear, the core
leaves the registers alone and always clears ``.bss``.

From reset to ``main()``
------------------------

remoteproc loads the ELF image into the core's TCM and asks the platform
management firmware to release the core from reset with the low vectors
(``LOVEC``, vector table at address 0); see :ref:`entry-point` for why the
ELF entry point must be 0.

.. graphviz::
   :caption: The boot path. Every box is a symbol in the image.

   digraph boot {
       rankdir=TB;
       node [shape=box, fontname="sans-serif", fontsize=10];
       edge [fontname="sans-serif", fontsize=9];

       reset [label="reset vector, 0x0\n(_vector_table)", shape=ellipse];
       boot [label="_boot (boot.S)\nstacks, FPU, caches off, ECC,\ncache invalidate"];
       mpu [label="Init_MPU() (mpu_r5.c)\n10 regions"];
       boot2 [label="boot.S\nbranch prediction, caches + MPU on,\nLOVEC, async aborts"];
       startup [label="_startup (xil-crt0.S)"];
       cpuinit [label="__cpu_init (cpu_init.S)\nfault registers, cycle counter"];
       crt [label="xil-crt0.S\nclear .sbss/.bss, stack,\n__libc_init_array()"];
       main [label="main() (main.cpp)", shape=ellipse];

       reset -> boot [label="ldr pc, =_boot"];
       boot -> mpu [label="bl"];
       mpu -> boot2;
       boot2 -> startup [label="b"];
       startup -> cpuinit [label="bl"];
       cpuinit -> crt;
       crt -> main [label="bl"];
   }

The sequence below is the one actually assembled: ``boot.S`` preprocessed
with the firmware's flags (``-DARMR5``, hard float, ``r5_config.h``), so the
branches for the Cortex-R52, other platforms and the SDT flow are gone.

Reset vector
~~~~~~~~~~~~

The vector table, at address 0, is eight ``ldr pc, =<handler>`` instructions,
whose targets are loaded from a literal pool right after the table. Slot 0,
reset, loads ``_boot``.

``_boot`` (``boot.S``)
~~~~~~~~~~~~~~~~~~~~~~

#. **Registers.** ``r0``–``r12`` are set to 0.
#. **Stacks.** The core switches through each processor mode and sets that
   mode's banked stack pointer to the top of its stack (the stacks are in
   BTCM; see :doc:`memory`):

   .. list-table::
      :header-rows: 1
      :widths: 25 15 30 30

      * - Mode
        - CPSR.M
        - Stack pointer
        - Size
      * - IRQ
        - ``0x12``
        - ``__irq_stack``
        - 1 KiB
      * - Supervisor
        - ``0x13``
        - ``__supervisor_stack``
        - 2 KiB
      * - Abort
        - ``0x17``
        - ``__abort_stack``
        - 1 KiB
      * - FIQ
        - ``0x11``
        - ``__fiq_stack``
        - 1 KiB
      * - Undefined
        - ``0x1B``
        - ``__undef_stack``
        - 1 KiB
      * - System
        - ``0x1F``
        - ``__stack``
        - 8 KiB

   In FIQ mode the banked ``r8``–``r12`` are cleared too. The core stays in
   **System mode**: ``main()`` and everything it calls run privileged, on the
   8 KiB system stack.
#. **FPU.** ``CPACR`` grants full access to coprocessors 10 and 11 (the
   VFP), ``FPEXC.EN`` enables the FPU, and ``d0``–``d15`` are cleared. A
   soft-float build would switch the FPU off again here; this one is
   hard-float, so it stays on.
#. **MPU and caches off.** ``SCTLR.M`` (MPU), ``SCTLR.C`` (data cache) and
   ``SCTLR.I`` (instruction cache) are cleared, with ``dsb``/``isb`` around
   the write.
#. **Auxiliary control (ACTLR)**, for the rest of the boot:

   * ``RSDIS`` (bit 17) set: return stack off;
   * ``BP`` (bits 16:15) = ``0b10``: branches always predicted not taken,
     history table not updated;
   * ``ATCMECEN``, ``B0TCMECEN``, ``B1TCMECEN`` (bits 25–27) set: ECC
     checking on ATCM and both BTCM banks;
   * ``CEC`` (bits 5:3) = ``0b000``: cache parity errors raise an abort.

#. **Cache invalidate.** The whole instruction cache (``ICIALLU``) and the
   whole data cache (the Cortex-R5's ``c15, c5, 0`` invalidate-all) are
   invalidated, between ``dsb`` and ``isb``. The caches hold garbage after
   reset and must not be enabled before this.
#. **Lockstep fault log and VINITHI**: skipped, see ``r5_config.h`` above.
#. **MPU table.** ``bl Init_MPU``, in C (see :doc:`memory` for the regions).
   It lives in the ``.boot`` section, next to ``_boot``.
#. **ACTLR again**: return stack and normal branch prediction back on
   (``RSDIS`` and ``BP`` cleared), and ``DBWR`` (bit 14) set, which disables
   write bursts to normal memory: the workaround for Arm erratum 780125.
#. **MPU and caches on.** ``SCTLR |= 0x1005``: ``M``, ``C`` and ``I``.
#. ``Print_DDRSize_Warning()``. It would report a DDR size that is not a
   power of two; its output goes through the BSP's debug printf, which is
   compiled out, and with the configured range there is nothing to report
   anyway.
#. **Low vectors.** ``SCTLR.V`` (bit 13) cleared: exceptions use the vector
   table at 0, not at ``0xFFFF0000``.
#. **Asynchronous aborts.** ``CPSR.A`` cleared, so imprecise data aborts are
   taken instead of left pending.
#. ``b _startup``.

IRQs and FIQs stay masked: nothing enables them until the event loop has set
up the interrupt controller.

``_startup`` (``xil-crt0.S``)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

#. ``bl __cpu_init`` (``cpu_init.S``):

   * clears the fault status and address registers (``DFSR``, ``IFSR``,
     ``DFAR``, ``IFAR``), ``PMXEVCNTR`` and the two thread ID registers
     ``TPIDRURW``/``TPIDRURO``;
   * clears the cycle counter's overflow flag (``PMOVSR`` bit 31);
   * sets ``PMCR`` bits ``E``, ``C``, ``D`` and ``X`` (``|= 0x1D``):
     performance counters enabled, cycle counter reset, **cycle counter
     counting every 64 cycles**, events exported;
   * enables the cycle counter (``PMCNTENSET`` bit 31).

#. Clears ``.sbss`` and ``.bss`` with word stores, from the linker symbols
   ``__sbss_start``/``__sbss_end`` and ``__bss_start__``/``__bss_end__``.
   ``.data`` needs no copy: remoteproc loaded it in place. The shared memory
   mailbox is outside ``.bss`` and is not cleared.
#. Sets the stack pointer to ``__stack`` again.
#. ``bl __libc_init_array`` (newlib): runs ``.preinit_array``, ``_init``
   (from ``crti.o``/``crtn.o``) and ``.init_array``. C++ constructors of
   global objects run here.
#. ``bl main``, with ``r0 = r1 = 0`` (``argc``/``argv``).
#. If ``main()`` returns: ``__libc_fini_array`` (destructors), then
   ``exit()``, which ends in an endless loop. The event loop never returns,
   so this does not happen.

The BSP's timer setup (``XTime_StartTTCTimer``) and clock setup
(``Xil_ClockInit``) are compiled out: their macros are not defined.

Exceptions
----------

The vector table's handlers, in ``asm_vectors.S``:

.. list-table::
   :header-rows: 1
   :widths: 10 20 70

   * - Offset
     - Exception
     - Handler
   * - ``0x00``
     - Reset
     - ``_boot``
   * - ``0x04``
     - Undefined instruction
     - ``Undefined``: stores the faulting address in
       ``UndefinedExceptionAddr``, calls ``UndefinedException()``.
   * - ``0x08``
     - Supervisor call
     - ``SVCHandler``: extracts the SVC number, calls ``SWInterrupt()``.
   * - ``0x0C``
     - Prefetch abort
     - ``PrefetchAbortHandler``: stores the address in
       ``PrefetchAbortAddr``, calls ``PrefetchAbortInterrupt()``.
   * - ``0x10``
     - Data abort
     - ``DataAbortHandler``: stores the address in ``DataAbortAddr``, calls
       ``DataAbortInterrupt()``.
   * - ``0x14``
     - (reserved)
     - ``nop``
   * - ``0x18``
     - IRQ
     - ``IRQHandler``, below.
   * - ``0x1C``
     - FIQ
     - ``FIQHandler``: calls ``FIQInterrupt()``.

Each C entry point in ``vectors.c`` calls the handler registered for that
exception in ``XExc_VectorTable`` (``xil_exception.c``), with the data
pointer registered with it. Only the IRQ entry is ever replaced, by the
interrupt controller driver (:doc:`interrupts`). The defaults:

* undefined instruction, prefetch abort and data abort: print the fault in a
  debug build (``DEBUG`` defined, which it is not) and then **loop forever**;
* SVC, FIQ and the rest: ``Xil_ExceptionNullHandler``, which also loops
  forever.

A fault therefore stops the core silently: Linux only notices that it no
longer answers doorbells (see :doc:`limitations`).

``IRQHandler`` saves ``r0``–``r3``, ``r12`` and ``lr``, plus the FPU's
caller-saved registers ``d0``–``d7``, ``FPSCR`` and ``FPEXC``, so interrupt
handlers may use floating point. It then calls ``IRQInterrupt()``, restores
everything and returns with ``subs pc, lr, #4``. Handlers are not nested: IRQs
stay masked while one runs.
