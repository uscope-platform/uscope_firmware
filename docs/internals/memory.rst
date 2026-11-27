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
Nothing is placed in DDR unless the firmware is built with ``R5_DDR=ON`` (see
"Code and data in DDR" below). A core's TCM is powered only while remoteproc has
the core up, which matters to anything Linux does with it (see
:doc:`shared_memory`).

Linker scripts
--------------

``linker/`` has these files:

* ``r5_0.ld`` and ``r5_1.ld``, one per core, passed to the linker with
  ``-T``. Each defines the core's memory regions and includes the shared
  layout:

  .. code-block:: text

     MEMORY
     {
         ATCM (rwx) : ORIGIN = 0x00000000, LENGTH = 64K
         BTCM (rw)  : ORIGIN = 0x00020000, LENGTH = 64K - 12 - 32
         CRASH (rw) : ORIGIN = 0x00020000 + 64K - 12 - 32, LENGTH = 32
         MAILBOX (rw) : ORIGIN = 0x00020000 + 64K - 12, LENGTH = 12
     }

     REGION_ALIAS("REGION_BOOT", ATCM);
     REGION_ALIAS("REGION_CODE", ATCM);
     REGION_ALIAS("REGION_STACK", BTCM);
     REGION_ALIAS("REGION_DATA", BTCM);
     REGION_ALIAS("REGION_CRASH", CRASH);
     REGION_ALIAS("REGION_MAILBOX", MAILBOX);

     INCLUDE r5_sections.ld

  The two files are identical apart from their comments, which give each
  core's global addresses. They are separate so that the cores can diverge
  (a core-specific region, a different split of TCM) without touching the
  other.
* ``r5_0_ddr.ld`` and ``r5_1_ddr.ld``, used instead with ``R5_DDR=ON``:
  the same TCM regions plus the core's DDR carve-out, with ``REGION_CODE``
  and ``REGION_DATA`` in DDR (see "Code and data in DDR" below), and
  ``r5_ddr_checks.ld``, which they include to check that each half is one
  MPU region.
* ``r5_sections.ld``, the section layout, written against the region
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
   * - ``.stack``
     - DATA
     - All six mode stacks, ``NOLOAD``, first in BTCM: the System stack's
       bottom is the start of BTCM (see "The stacks" below).
   * - ``.data``
     - DATA
     - Initialised variables. Loaded in place by remoteproc: no copy at
       startup.
   * - ``.sbss``, ``.bss``
     - DATA
     - Zero-initialised variables, ``NOLOAD``, cleared by ``xil-crt0.S``.
   * - ``.crash_record``
     - CRASH
     - The crash record, ``NOLOAD``, see :doc:`crashes`.
   * - ``.shm_mailbox``
     - MAILBOX
     - The shared memory mailbox, ``NOLOAD``, see :doc:`shared_memory`.

``.data`` and ``.bss`` are written while the program runs, but placing them in
BTCM, not ATCM, keeps them off the instruction fetch path.

The resulting map of the skeleton's R5_0 image:

.. code-block:: text

   ATCM  0x00000  .vectors      0x400   vector table, _boot (0x3c), Init_MPU
         0x00400  .bootdata     0x180
         0x00580  .text         0xe64   _startup, __cpu_init, main, panic, ...
         0x013e4  .note.gnu.build-id
         0x01408  .init, .fini
         0x01420  .rodata       0x308
         0x01728  .ARM.exidx, .eh_frame, .init_array, .fini_array
         ...      free (about 58 KiB)

   (0x10000 - 0x1ffff: not mapped; the System stack's guard)

   BTCM  0x20000  .stack                _stack_end          (bottom of the System stack)
         0x22000                        __stack             (System, 8 KiB)
         0x22400                        __irq_stack         (1 KiB)
         0x22c00                        __supervisor_stack  (2 KiB)
         0x23000                        __abort_stack       (1 KiB)
         0x23400                        __fiq_stack         (1 KiB)
         0x23800                        __undef_stack       (1 KiB)
         0x23800  .data         0x03c
         0x2383c  .bss          0x8d4   (2 KiB of it is the GIC handler table)
         ...      free (about 47 KiB)
         0x2ffd4  .crash_record 32 bytes
         0x2fff4  .shm_mailbox  12 bytes

Each ``__*_stack`` symbol is the *top* of its stack; stacks grow down towards
the previous symbol.

The stacks
~~~~~~~~~~

The stacks come first in BTCM, with the System stack, which ``main()`` and
everything it calls use, at the bottom: ``_stack_end`` is ``0x20000``, the
start of BTCM, and an assertion in ``r5_sections.ld`` keeps it there. Below
it are the 64 KiB between ATCM and BTCM, which the MPU does not map (see
"The MPU"). So the System stack's guard is the whole hole: the first write
past its bottom faults, whatever the size of the stack frame, and nothing of
the firmware's is overwritten first (see :doc:`crashes`). The other mode
stacks sit above it, unguarded.

Stack sizes
~~~~~~~~~~~

The sizes are linker symbols with defaults:

.. code-block:: text

   _STACK_SIZE            = DEFINED(_STACK_SIZE)            ? _STACK_SIZE            : 0x2000;
   _ABORT_STACK_SIZE      = ... 1024;
   _SUPERVISOR_STACK_SIZE = ... 2048;
   _IRQ_STACK_SIZE        = ... 1024;
   _FIQ_STACK_SIZE        = ... 1024;
   _UNDEF_STACK_SIZE      = ... 1024;

so any of them can be overridden at link time, e.g.
``-Wl,--defsym=_STACK_SIZE=0x4000``.

There is no heap: the firmware does not allocate memory at run time (see
:doc:`runtime`).

Program headers
~~~~~~~~~~~~~~~

The linker emits four ``LOAD`` segments, which is what remoteproc acts on:

.. code-block:: text

   Type  Offset    VirtAddr    FileSiz  MemSiz   Flg
   LOAD  0x001000  0x00000000  0x01740  0x01740  RWE    ATCM: code and constants
   LOAD  0x003000  0x00020000  0x0383c  0x04110  RW     BTCM: stacks, .data, .bss
   LOAD  0x000fd4  0x0002ffd4  0x00000  0x00020  RW     the crash record
   LOAD  0x000ff4  0x0002fff4  0x00000  0x0000c  RW     the mailbox

remoteproc copies each segment's file contents to its address and zeroes the
rest of its memory size. The stacks come before ``.data`` in the BTCM
segment, so the ELF file carries them as 14 KiB of zeros; that only makes the
file larger. So ``.bss``, the stacks, the crash record and the
mailbox are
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

The firmware maps **only what it uses**. Anything else, DDR in particular,
is not mapped, and the boot code leaves the background region disabled
(``SCTLR.BR`` = 0), so any access outside the map is an abort, caught by
``panic()`` (:doc:`crashes`). A bug on the R5, a wild pointer or an
overflowing stack, cannot reach Linux's memory, the secure firmware or the
other core.

That is a departure from the BSP. Its ``Init_MPU()`` mapped all of DDR_LOW as
normal read/write memory, plus OCM, QSPI, PCIe and CoreSight. During
development, an overflowing stack ran past the end of BTCM into Linux's DDR
and then through the core's own code, and Linux itself hung. The table in
``Init_MPU()`` (``mpu_r5.c``) is the firmware's own:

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
     - 64 KiB
     - normal, write-back, write-allocate
     - ATCM: code and constants
   * - 1
     - ``0x00020000``
     - 64 KiB
     - normal, write-back, write-allocate, execute-never
     - BTCM: stacks, data. Execute-never: nothing runs from it
   * - 2
     - ``0x80000000``
     - 1 GiB
     - strongly ordered, execute-never
     - PL: LPD-PL (512 MiB), FPD-PL HPM0 and HPM1 (256 MiB each)
   * - 3
     - ``0xF9000000``
     - 1 MiB
     - device, execute-never
     - RPU GIC
   * - 4
     - ``0xFD000000``
     - 16 MiB
     - device, execute-never
     - FPD peripherals
   * - 5
     - ``0xFE000000``
     - 16 MiB
     - device, execute-never
     - upper LPD peripherals
   * - 6
     - ``0xFF000000``
     - 16 MiB
     - device, execute-never
     - lower LPD peripherals: IPI, timers, CAN, CSU, PMU...
   * - 7
     - ``0xFFE00000``
     - 1 MiB
     - **no access**
     - both RPU cores' TCM through their global addresses
   * - 8
     - ``0xFFFC0000``
     - 256 KiB
     - **no access**
     - OCM, where the secure firmware (ATF) runs
   * - (9)
     - ``__r5_ddr_code_start``
     - ``__r5_ddr_code_size``
     - normal, write-back, write-allocate, **read-only**
     - code half of the core's DDR carve-out, only with ``R5_DDR=ON`` (below)
   * - (10)
     - ``__r5_ddr_data_start``
     - ``__r5_ddr_data_size``
     - normal, write-back, write-allocate, execute-never
     - data half of the core's DDR carve-out, only with ``R5_DDR=ON``
   * - 9 or 11
     - the window
     - window size
     - normal, **non-cacheable**, shared, execute-never
     - shared memory window, added at run time (:doc:`shared_memory`)

All regions but the DDR code half give full access to privileged and user
code. Regions 7 and 8 are
inside region 6 and override it, being numbered higher.

ATCM and BTCM are mapped exactly, as two 64 KiB regions rather than one
region over both. The R5's addresses between and above them
(``0x10000``–``0x1FFFF``, ``0x30000`` up) are not TCM: they would reach DDR.

Of the 16 regions, 9 are used at boot and the window takes the next, leaving
six free (four with ``R5_DDR=ON``).

Code and data in DDR
~~~~~~~~~~~~~~~~~~~~

Each core has a private 8 MiB DDR carve-out: a ``reserved-memory`` region
with ``no-map``, given to the core in the device tree as its remoteproc
``memory-region`` (``uscope_r5_0.dtsi`` and ``uscope_r5_1.dtsi`` in
``meta-uscope-k26``):

.. list-table::
   :header-rows: 1

   * - Core
     - Region
     - Code half (read-only, executable)
     - Data half (read/write, execute-never)
   * - R5_0
     - ``rproc0``
     - ``0x09800000``, 4 MiB
     - ``0x09C00000``, 4 MiB
   * - R5_1
     - ``rproc1``
     - ``0x0A000000``, 4 MiB
     - ``0x0A400000``, 4 MiB

The default build does not use it. Configuring with ``-DR5_DDR=ON`` (or the
``r5-ddr`` preset) links each core with ``linker/r5_<core>_ddr.ld`` instead
of ``r5_<core>.ld``, which places:

* in ATCM: the vectors, the boot code, ``.bootdata`` (written by
  ``Init_MPU()`` before the MPU is on) and functions marked ``TCM_CODE``;
* in BTCM: the stacks, then variables marked ``TCM_DATA``, and at its end the
  crash record and the mailbox, which Linux reaches through the core's global
  TCM address;
* in the DDR code half: ``.text``, ``.rodata`` and the other read-only
  sections;
* in the DDR data half: ``.data``, ``.sbss`` and ``.bss``.

``r5_sections.ld`` names these places ``REGION_BOOT``, ``REGION_CODE``,
``REGION_STACK`` and ``REGION_DATA``; the TCM-only scripts alias the first two
to ATCM and the other two to BTCM, so the default image is unchanged.

Each half is one MPU region (the table above): 4 MiB, aligned to 4 MiB, which
``r5_ddr_checks.ld`` asserts. ``Init_MPU()`` maps them from the
``__r5_ddr_code_*`` and ``__r5_ddr_data_*`` symbols the script defines
(declared weak, so 0 in the TCM-only build, where nothing is mapped). Both are
cached write-back: the carve-out is the core's alone, so no cache maintenance
is needed. The code half is read-only, so a wild write faults instead of
corrupting the program; the data half is execute-never.

remoteproc loads the DDR segments into the carve-out from the ELF like the TCM
ones (DDR has the same address for the R5 and Linux). The core still boots
from address 0, so the vectors and boot code stay in ATCM.

DDR is slower than TCM on a cache miss, and the caches are 32 KiB each. Code
that must run in bounded time (interrupt handlers, the control loop) and the
data it touches every period can be kept in TCM with the marks from
``src/hal/tcm.h``:

.. code-block:: cpp

   #include "tcm.h"

   TCM_CODE void control_step() { ... }
   TCM_DATA static int32_t samples[256];

``TCM_DATA`` variables are loaded from the ELF file and not cleared at
startup; uninitialised ones are zero because the file holds zeros for them.

Region sizes are powers of two from 32 bytes to 4 GiB, and a region's base
must be aligned to its size. That constraint is why the shared memory window
is limited to 1 MiB (see :doc:`shared_memory`).

Caches
------

The R5 has separate 32 KiB instruction and data caches with 32-byte lines.
They are invalidated and enabled by ``boot.S`` (see :doc:`startup`). TCM is
never cached, and device and strongly ordered regions are not either, so
the caches only matter with ``R5_DDR=ON``.

The R5's caches are **not coherent** with the APU's: data the R5 reads from
cached DDR may be a stale copy, and data it writes may sit in its cache where
Linux cannot see it. That is why the shared memory window is mapped
non-cacheable, and why a carve-out, which is cached, must stay private to its
core. Should cached memory ever be shared with Linux, it needs cache
maintenance by hand: ``Xil_DCacheInvalidateRange()`` before reading what
Linux wrote, ``Xil_DCacheFlushRange()`` before telling Linux about what the
R5 wrote, on 32-byte aligned buffers.
