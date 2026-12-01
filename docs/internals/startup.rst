Startup
=======

Where the code comes from
-------------------------

The code that brings a core from reset to ``main()`` (``src/init`` and most of
``Includes``) is AMD's **standalone BSP**, version 9.6, from the
``embeddedsw`` sources shipped with Vitis 2026.2. It is MIT licensed; the
copied files keep their headers.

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
     - ``Init_MPU()``: the MPU region table, the firmware's own (see
       :doc:`memory`).
   * - ``xil_mpu_r5.c``
     - MPU region management at run time (``Xil_SetMPURegionByRegNum()``
       and friends), used by the shared memory driver.
   * - ``xil_cache.c``
     - Cache maintenance by range (``Xil_DCacheFlushRange()`` and friends).

``asm_vectors.S`` is changed in one place: ``FIQHandler`` saves the FPU
registers. The headers in ``Includes`` are the ones these files include.

Configuration
-------------

The BSP is configured by plain preprocessor macros in ``Includes/r5_config.h``,
written by hand, instead of the files Vitis generates from the hardware
design (``xparameters.h``, ``bspconfig.h``...). It defines the only two macros
the code needs:

.. list-table::
   :header-rows: 1
   :widths: 35 15 50

   * - Macro
     - Value
     - Effect
   * - ``LOCKSTEP_MODE_DEBUG``
     - ``0``
     - Only matters together with ``PROCESSOR_ACCESS_VALUE``.
   * - ``PROCESSOR_ACCESS_VALUE``
     - ``0``
     - Bit 0 clear: the core does **not** touch the RPU control registers in
       the low-power domain (``RPU_GLBL_CNTL``, ``RPU_n_CFG``,
       ``RPU_n_PWRCTL``). See below.

Under remoteproc, Linux and the platform management firmware own the RPU
control registers and set up the vectors for a TCM boot. With
``PROCESSOR_ACCESS_VALUE`` 0 the core leaves those registers alone and
always clears ``.bss``, also after a remoteproc stop and start.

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
       mpu [label="Init_MPU() (mpu_r5.c)\n9 regions"];
       boot2 [label="boot.S\nbranch prediction, caches + MPU on,\nLOVEC, async aborts"];
       startup [label="_startup (xil-crt0.S)"];
       cpuinit [label="__cpu_init (cpu_init.S)\nfault registers, cycle counter"];
       crt [label="xil-crt0.S\nclear .sbss/.bss, stack,\n__libc_init_array()"];
       main [label="main() (src/app/r5_<core>.cpp)", shape=ellipse];

       reset -> boot [label="ldr pc, =_boot"];
       boot -> mpu [label="bl"];
       mpu -> boot2;
       boot2 -> startup [label="b"];
       startup -> cpuinit [label="bl"];
       cpuinit -> crt;
       crt -> main [label="bl"];
   }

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
        - 1 KiB (2 KiB on R5_0)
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
        - 8 KiB (16 KiB on R5_0)

   In FIQ mode the banked ``r8``–``r12`` are cleared too. The core stays in
   **System mode**: ``main()`` and everything it calls run privileged, on the
   system stack.
#. **FPU.** ``CPACR`` grants full access to coprocessors 10 and 11 (the
   VFP), ``FPEXC.EN`` enables the FPU, and ``d0``–``d15`` are cleared.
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
#. **MPU table.** ``bl Init_MPU``, in C: maps only what the firmware uses
   (see :doc:`memory`).
#. **ACTLR again**: return stack and normal branch prediction back on
   (``RSDIS`` and ``BP`` cleared), and ``DBWR`` (bit 14) set, which disables
   write bursts to normal memory: the workaround for Arm erratum 780125.
#. **MPU and caches on.** ``SCTLR |= 0x1005``: ``M``, ``C`` and ``I``.
#. **Low vectors.** ``SCTLR.V`` (bit 13) cleared: exceptions use the vector
   table at 0, not at ``0xFFFF0000``.
#. **Asynchronous aborts.** ``CPSR.A`` cleared, so imprecise data aborts are
   taken instead of left pending.
#. ``b _startup``.

IRQs and FIQs stay masked: nothing enables IRQs until the event loop has set
up the interrupt controller, and FIQ only once an application has connected
a handler to it and unmasked it (``fiq_enable()``).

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
   ``.data`` needs no copy: remoteproc loaded it in place. The crash record
   is outside ``.bss`` and is not cleared.
#. Sets the stack pointer to ``__stack`` again.
#. ``bl __libc_init_array`` (newlib): runs ``.preinit_array``, ``_init``
   (from ``crti.o``/``crtn.o``) and ``.init_array``. C++ constructors of
   global objects run here.
#. ``bl main``, with ``r0 = r1 = 0`` (``argc``/``argv``).
#. If ``main()`` returns, ``exit()``: ``panic()`` (:doc:`crashes`). The event
   loop never returns.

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
     - ``FIQHandler``: saves the FPU registers like ``IRQHandler``, calls
       ``FIQInterrupt()``.

Each C entry point in ``vectors.c`` calls the handler registered for that
exception in ``XExc_VectorTable`` (``xil_exception.c``). The firmware replaces
the BSP's defaults before ``main()``:

* IRQ: the interrupt controller's dispatcher (:doc:`interrupts`);
* undefined instruction, prefetch abort, data abort, SVC and FIQ: the
  handlers in ``panic.c``, which stop the core and record why (:doc:`crashes`).
  An application then replaces the FIQ one with its PL interrupt handler
  (:doc:`scheduler`).

``IRQHandler`` saves ``r0``–``r3``, ``r12`` and ``lr``, plus the FPU's
caller-saved registers ``d0``–``d7``, ``FPSCR`` and ``FPEXC``, so interrupt
handlers may use floating point. It then calls ``IRQInterrupt()``, restores
everything and returns with ``subs pc, lr, #4``. Handlers are not nested: IRQs
stay masked while one runs, except in code a handler runs through
``irq_run_nested()``, such as the scheduler's tasks (see :doc:`interrupts`).
