Memory
======

Tightly coupled memory
----------------------

In split mode each R5 core has its own 128 KiB of TCM in two 64 KiB banks:

* **ATCM**, at local address ``0x00000000``;
* **BTCM**, at local address ``0x00020000``.

"Local" is the core's own view: both cores see their own TCM at the same
addresses. The rest of the system, including Linux and remoteproc, reaches
each bank through a global address:

.. list-table::
   :header-rows: 1

   * - Core
     - ATCM (global)
     - BTCM (global)
     - remoteproc device
   * - R5_0
     - ``0xFFE00000``
     - ``0xFFE20000``
     - ``ffe00000.r5f``
   * - R5_1
     - ``0xFFE90000``
     - ``0xFFEB0000``
     - ``ffe90000.r5f``

TCM is single-cycle memory, separate from the caches. The firmware lives
entirely in it: code and read-only data in ATCM, everything writable in BTCM.
Nothing is placed in DDR. A core's TCM is powered only while remoteproc has
the core up, which matters to anything Linux does with it (see
:doc:`shared_memory`).

Linker scripts
--------------

``linker/`` has three files:

* ``r5_0.ld`` and ``r5_1.ld``, one per core, passed to the linker with
  ``-T``. Each defines the core's memory regions and includes the shared
  layout:

  .. code-block:: text

     MEMORY
     {
         ATCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
         BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K - 12
         MAILBOX (rw) : ORIGIN = 0x00020000 + 64K - 12, LENGTH = 12
     }

     REGION_ALIAS("REGION_CODE", ATCM);
     REGION_ALIAS("REGION_DATA", BTCM);
     REGION_ALIAS("REGION_MAILBOX", MAILBOX);

     INCLUDE r5_sections.ld

  The two files are identical apart from their comments, which give each
  core's global addresses. They are separate so that the cores can diverge
  (a core-specific region, a different split of TCM) without touching the
  other.
* ``r5_sections.ld``, the section layout, written against the three region
  aliases rather than the regions themselves. It is derived from the
  linker script Vitis generates for the R5 (MIT), with every DDR placement
  moved into TCM and the sections of other architectures removed
  (``.mmu_tbl``, the MicroBlaze/PowerPC small-data sections ``.sdata2``,
  ``.sbss2`` and ``_SDA_BASE_``, ``.interp``, ``.fixup``...).

Section placement
~~~~~~~~~~~~~~~~~

.. list-table::
   :header-rows: 1
   :widths: 20 15 65

   * - Section
     - Region
     - Contents
   * - ``.vectors``
     - CODE
     - ``KEEP(*(.vectors))``, the exception vector table, first, then
       ``*(.boot)``: ``_boot`` and ``Init_MPU()``.
   * - ``.bootdata``
     - CODE
     - Data written during boot by ``Init_MPU()`` (the MPU configuration
       table).
   * - ``.text``
     - CODE
     - All code, plus ARM/Thumb glue and veneers.
   * - ``.note.gnu.build-id``
     - CODE
     - The build ID note, see :ref:`build-id`.
   * - ``.init``, ``.fini``
     - CODE
     - ``_init``/``_fini`` from ``crti.o``/``crtn.o``.
   * - ``.rodata``
     - CODE
     - Constants.
   * - ``.ARM.exidx``, ``.eh_frame``
     - CODE
     - Unwinding tables (near empty: no C++ exceptions).
   * - ``.preinit_array``, ``.init_array``, ``.fini_array``
     - CODE
     - Constructor and destructor tables, run by ``__libc_init_array``.
   * - ``.data``
     - DATA
     - Initialised variables. Loaded in place by remoteproc: no copy at
       startup.
   * - ``.sbss``, ``.bss``
     - DATA
     - Zero-initialised variables, ``NOLOAD``, cleared by ``xil-crt0.S``.
   * - ``.heap``
     - DATA
     - ``_HEAP_SIZE`` bytes (8 KiB), ``NOLOAD``.
   * - ``.stack``
     - DATA
     - All six mode stacks, ``NOLOAD``.
   * - ``.shm_mailbox``
     - MAILBOX
     - The shared memory mailbox, ``NOLOAD``, see :doc:`shared_memory`.

``.data`` and ``.bss`` are written while the program runs, but placing them in
BTCM, not ATCM, keeps them off the instruction fetch path.

The resulting map of the skeleton's R5_0 image:

.. code-block:: text

   ATCM  0x00000  .vectors      0x76c   vector table, _boot (0x3c), Init_MPU
         0x00770  .bootdata     0x180
         0x008f0  .text         0xc84   _startup, __cpu_init, main, ...
         0x01574  .note.gnu.build-id
         0x01598  .init, .fini
         0x015b0  .rodata       0x380
         0x01930  .eh_frame, .init_array, .fini_array
         ...      free (about 57 KiB)

   BTCM  0x20000  .data         0x040
         0x20040  .bss          0x9a4   (2 KiB of it is the GIC handler table)
         0x209f0  .heap         8 KiB   _heap_start = end
         0x229f0  .stack                _stack_end
         0x249f0                        __stack             (System, 8 KiB)
         0x24df0                        __irq_stack         (1 KiB)
         0x255f0                        __supervisor_stack  (2 KiB)
         0x259f0                        __abort_stack       (1 KiB)
         0x25df0                        __fiq_stack         (1 KiB)
         0x261f0                        __undef_stack       (1 KiB)
         ...      free (about 39 KiB)
         0x2fff4  .shm_mailbox  12 bytes

Each ``__*_stack`` symbol is the *top* of its stack; stacks grow down towards
the previous symbol.

Stack and heap sizes
~~~~~~~~~~~~~~~~~~~~

The sizes are linker symbols with defaults:

.. code-block:: text

   _STACK_SIZE            = DEFINED(_STACK_SIZE)            ? _STACK_SIZE            : 0x2000;
   _HEAP_SIZE             = DEFINED(_HEAP_SIZE)             ? _HEAP_SIZE             : 0x2000;
   _ABORT_STACK_SIZE      = ... 1024;
   _SUPERVISOR_STACK_SIZE = ... 2048;
   _IRQ_STACK_SIZE        = ... 1024;
   _FIQ_STACK_SIZE        = ... 1024;
   _UNDEF_STACK_SIZE      = ... 1024;

so any of them can be overridden at link time, e.g.
``-Wl,--defsym=_STACK_SIZE=0x4000``.

The heap starts at ``end`` (``= _heap_start``), which is where newlib's
``_sbrk`` from libnosys starts handing out memory. That ``_sbrk`` has no upper
bound: allocating more than ``_HEAP_SIZE`` runs into the System stack without
any error (see :doc:`limitations`).

Program headers
~~~~~~~~~~~~~~~

The linker emits three ``LOAD`` segments, which is what remoteproc acts on:

.. code-block:: text

   Type  Offset    VirtAddr    FileSiz  MemSiz   Flg
   LOAD  0x001000  0x00000000  0x0193c  0x0193c  RWE    ATCM: code and constants
   LOAD  0x003000  0x00020000  0x00040  0x061f0  RW     BTCM: .data + .bss, heap, stacks
   LOAD  0x000ff4  0x0002fff4  0x00000  0x0000c  RW     the mailbox

remoteproc copies each segment's file contents to its address and zeroes the
rest of its memory size. So ``.bss``, the heap, the stacks and the mailbox are
zeroed at load, before the core starts. The firmware does not rely on that:
``xil-crt0.S`` clears ``.bss`` itself, and the mailbox is initialised
explicitly.

.. _entry-point:

The entry point
~~~~~~~~~~~~~~~

.. code-block:: text

   ENTRY(_vector_table)

The entry point must be the vector table at address 0, not ``_boot``.

remoteproc hands the ELF entry point to the platform management firmware as
the core's *boot address* (``zynqmp_pm_request_wake()`` in
``drivers/firmware/xilinx/zynqmp-pm.c``). On ZynqMP, 0 means "boot from TCM
with the low vectors"; any other value is taken as a DDR boot address, which
the firmware rejects:

.. code-block:: text

   remoteproc remoteproc0: Booting fw image uscope/rpu_0.elf, size 21536
   failed to set RPU Boot address 0x3c
   remoteproc remoteproc0: failed to boot rpu, err -22

That is what happened with ``ENTRY(_boot)``, ``_boot`` being at ``0x3c``. The
core always starts at its reset vector anyway, which jumps to ``_boot``, so
the boot path is the same either way.

An assertion at the end of ``r5_sections.ld`` makes the link fail if anything
ends up in front of the vector table:

.. code-block:: text

   ASSERT(_vector_table == ORIGIN(REGION_CODE) && ORIGIN(REGION_CODE) == 0,
          "the vector table must be at address 0")

.. _build-id:

The build ID note
~~~~~~~~~~~~~~~~~

Some toolchains, the Vitis ones included, pass ``--build-id`` to the linker by
default, which adds a ``.note.gnu.build-id`` section. A linker script that
does not place it leaves it to the linker, which put it at address 0 and moved
the vector table to ``0x28``: the core would have jumped into the note on
reset. The section now has a place after ``.text``, and the assertion above
guards against anything similar.

The mailbox
~~~~~~~~~~~

The last 12 bytes of BTCM are taken out of the ``BTCM`` region and given to a
``MAILBOX`` region holding only ``.shm_mailbox``. Being outside ``.data`` and
``.bss``, it is never cleared by the startup code, and Linux can write it at a
fixed global address. A second assertion pins it where the kernel module
expects it:

.. code-block:: text

   ASSERT(ADDR(.shm_mailbox) == 0x2FFF4 && SIZEOF(.shm_mailbox) == 12,
          "the shm mailbox must be the last 12 bytes of BTCM (0x2FFF4)")

See :doc:`shared_memory` for what it holds.

The MPU
-------

The Cortex-R5 has no MMU: addresses are physical, and a **memory protection
unit** gives each address range its memory type, cacheability, shareability
and access rights. It has 16 regions; where regions overlap, the one with the
**higher number wins**.

``Init_MPU()`` (``mpu_r5.c``) programs 10 of them at boot, from the ZynqMP
memory map and the DDR range in ``r5_config.h``:

.. list-table::
   :header-rows: 1
   :widths: 5 18 10 32 35

   * - #
     - Base
     - Size
     - Type
     - What
   * - 0
     - ``0x00000000``
     - 2 GiB
     - normal, write-back, write-allocate, not shared
     - DDR_LOW (and the TCM addresses, which TCM serves regardless)
   * - 1
     - ``0x80000000``
     - 1 GiB
     - strongly ordered
     - PL: LPD-PL (512 MiB), FPD-PL HPM0 and HPM1 (256 MiB each)
   * - 2
     - ``0xC0000000``
     - 512 MiB
     - device
     - QSPI linear
   * - 3
     - ``0xE0000000``
     - 256 MiB
     - device
     - PCIe low
   * - 4
     - ``0xF8000000``
     - 16 MiB
     - device
     - CoreSight STM
   * - 5
     - ``0xF9000000``
     - 1 MiB
     - device
     - RPU GIC
   * - 6
     - ``0xFD000000``
     - 16 MiB
     - device
     - FPD peripherals
   * - 7
     - ``0xFE000000``
     - 16 MiB
     - device
     - upper LPD peripherals
   * - 8
     - ``0xFF000000``
     - 16 MiB
     - device
     - lower LPD peripherals, CSU, PMU, TCM (global), IPI
   * - 9
     - ``0xFFFC0000``
     - 256 KiB
     - normal, write-back, write-allocate
     - OCM
   * - 10
     - the window
     - window size
     - normal, **non-cacheable**, shared, execute-never
     - shared memory window, added at run time (:doc:`shared_memory`)

All regions give full access to privileged and user code.

The DDR region is sized from ``r5_config.h``: ``0x7FFFFFFF - 0x00100000 + 1``
rounds up to a 2 GiB region. Because the configured DDR starts at
``0x00100000`` (the BSP's convention for "DDR is mapped at 0"), the region is
placed at 0 and covers the TCM addresses too; TCM accesses are served by TCM
whatever the MPU says.

The six free regions (10–15) are for the firmware. The shared memory driver
takes one, and reuses it when the window moves.

Region sizes are powers of two from 32 bytes to 4 GiB, and a region's base
must be aligned to its size. That constraint is why the shared memory window
is limited to 1 MiB (see :doc:`shared_memory`).

Caches
------

The R5 has separate 32 KiB instruction and data caches with 32-byte lines.
They are invalidated and enabled by ``boot.S`` (see :doc:`startup`) and from
then on apply to every **normal cacheable** region above: DDR and OCM. TCM is
never cached, and device and strongly ordered regions are not either.

The R5's caches are **not coherent** with the APU's. Data the R5 reads from
cacheable DDR may be a stale copy, and data it writes may sit in its cache
where Linux cannot see it. The firmware avoids the problem by never touching
cacheable DDR: code and data are in TCM, and the shared memory window gets its
own non-cacheable region. Code that does use cacheable DDR must maintain the
cache by hand, with ``Xil_DCacheInvalidateRange()`` before reading what Linux
wrote and ``Xil_DCacheFlushRange()`` before telling Linux about what it wrote,
on 32-byte aligned buffers.
