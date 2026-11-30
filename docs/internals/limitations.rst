Limitations and design decisions
================================

Known limitations
-----------------

The window needs the remoteproc hook
   ``ucube_lkm`` sends a core its window from a remoteproc start hook, found
   through ``ucube,rproc`` in the device tree (see :doc:`shared_memory`). If
   the property is missing, or the remoteproc driver has not probed when the
   module loads, the module warns and sends the window only at load: a core
   started or restarted later gets none until the module is reloaded.

No doorbell on a crash
   ``panic()`` records why the core stopped (:doc:`crashes`) but does not tell
   Linux. Linux learns of a crash by timing out, then reads the crash record
   or the log. Now that every doorbell carries a typed message, a crash
   message is possible: it would not be mistaken for an answer.

Only the System stack is guarded
   The unmapped memory below BTCM catches the System stack overflowing. The
   IRQ, Supervisor, Abort, FIQ and Undefined stacks sit above it, unguarded:
   an IRQ handler overflowing its stack (1 KiB, 8 KiB on R5_0, where the
   scheduler's tasks run on it) runs into the top of the System stack
   unnoticed.

Periodic tasks share one tick
   The scheduler runs every task due in a tick from the same interrupt, one
   after the other, without preemption: a task longer than a tick delays the
   next one (counted as an overrun) rather than being preempted by it (see
   :doc:`scheduler`).

Parsing floating point stops the core
   ``strtod``, ``atof`` and ``scanf("%f")`` use newlib's number conversion,
   which needs the allocator; it always fails, and they end in ``abort()``
   (see :doc:`runtime`). Formatting floating point with ``printf`` works.

No time source
   ``time()``, ``clock()`` and ``gettimeofday()`` fail: their system calls
   are still libnosys stubs, waiting for a timebase.

Logging from the background only
   The log area has a single writer and no locking. ``printf`` and friends
   must not be called from interrupt handlers (see :doc:`runtime`).

No feedback on a refused window
   If the firmware refuses an announced window, Linux is not told. With the
   module's 1 MiB cap this does not happen, but a mismatch between firmware
   and module would only show as requests answered without running the
   handler, and in the log if an earlier window is still mapped.

Split mode only
   Lockstep mode merges both cores' TCM into one 256 KiB space at different
   addresses, and runs one image on both cores. The linker scripts, the
   crash record addresses and the per-core IPI channels all assume split
   mode.

Peripheral registers are wide open
   The MPU keeps the R5 out of DDR (except the shared memory window and,
   with ``R5_DDR=ON``, its own carve-out), OCM and the other core's TCM, but
   maps all FPD and LPD peripheral registers, clock and reset controllers
   included: a bug writing there can still disturb the rest of the system. They are
   mapped whole so drivers (CAN, timers...) need no MPU change.

Design decisions
----------------

IPI messages and a window instead of rpmsg
   remoteproc can also set up virtio rings and rpmsg channels, described by a
   resource table in the firmware, with OpenAMP and libmetal on the R5 side.
   That is a general message bus; the uScope's needs are a small management
   channel (the 32-byte IPI messages) and a block of shared memory for the
   application's protocol, so the firmware and the kernel module implement
   exactly that and stay small.

A hand-written BSP configuration
   The startup code comes from AMD's BSP, configured through its plain
   preprocessor macros: the four it needs are written by hand in
   ``r5_config.h``. The firmware then builds with any ``arm-none-eabi``
   toolchain, from the command line or an IDE, and its configuration stays
   the same across hardware design and tool versions.

The kernel allocates the window
   No ``reserved-memory`` carve-out in the device tree: the kernel module
   allocates the window like any other DMA buffer, and the firmware learns
   where it is at run time, from an IPI message the module pushes whenever
   remoteproc starts the core. The cost is that hook, and the 1 MiB cap that
   comes from CMA's alignment.

The window is uncached on both sides
   Simpler than cache maintenance, and fast enough for the control and status
   traffic it carries. Bulk data, if it ever comes, would go in a separate,
   cached buffer with explicit maintenance.

The firmware leaves the RPU control registers alone
   ``PROCESSOR_ACCESS_VALUE = 0``: Linux and the platform management firmware
   configure the RPU, the vectors and the cores' power, and the firmware
   leaves that to them (see :doc:`startup`).

No allocation at run time
   Every object has a place fixed at link time; there is no heap. Memory use
   is known from the map file, nothing fragments or runs out at run time,
   and allocating code does not link (see :doc:`runtime`).

C++23 without a runtime
   The drivers, the event loop and the application are C++23, without the
   parts that need a runtime: exceptions, RTTI, the heap. Register access
   goes through the register maps in ``src/regs``: each peripheral is a struct laid out
   like its register block, its offsets checked with ``static_assert``. A
   register with bits is a struct of bitfields, one named field per bit or
   group of bits in the reference manual's order, each checked against its
   bit position at compile time; a write names the bits it sets
   (``write({.interval = 1, .reset = 1})``). It all compiles to single loads
   and stores. The headers that Linux shares
   (``ipc.h``) and the BSP-derived startup code stay in C.
