Limitations and design decisions
================================

Known limitations
-----------------

Module reload runs a request on the freed window
   When ``ucube_lkm`` is reloaded while a core runs, its check-in doorbell
   reaches the core before the new window is announced, and the core runs the
   request handler on the old window, which the kernel has already freed (see
   :doc:`shared_memory`). Two possible fixes: make the check-in recognisable
   (for example, the module zeroes ``addr`` in the mailbox before ringing,
   which needs a safe way to know the core is running, such as asking
   remoteproc), or have the firmware treat the first doorbell after a quiet
   period as a check-in. Until then, stop the cores before reloading the
   module.

No doorbell on a crash
   ``panic()`` records why the core stopped (:doc:`crashes`) but does not ring
   Linux: a doorbell would look like the answer to a pending request. Linux
   learns of a crash by timing out, then reads the crash record or the log.

Only the System stack is guarded
   The unmapped memory below BTCM catches the System stack overflowing. The
   IRQ, Supervisor, Abort, FIQ and Undefined stacks sit above it, unguarded:
   an IRQ handler overflowing its 1 KiB stack runs into the top of the System
   stack unnoticed.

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
   and module would go unnoticed except through the mailbox (see
   :doc:`../usage/echo`).

Split mode only
   Lockstep mode merges both cores' TCM into one 256 KiB space at different
   addresses, and runs one image on both cores. The linker scripts, the
   mailbox addresses and the per-core IPI channels all assume split mode.

Peripheral registers are wide open
   The MPU keeps the R5 out of DDR (except the shared memory window and,
   with ``R5_DDR=ON``, its own carve-out), OCM and the other core's TCM, but
   maps all FPD and LPD peripheral registers, clock and reset controllers
   included: a bug writing there can still disturb the rest of the system. They are
   mapped whole so drivers (CAN, timers...) need no MPU change.

Design decisions
----------------

A doorbell and a window instead of rpmsg
   remoteproc can also set up virtio rings and rpmsg channels, described by a
   resource table in the firmware, with OpenAMP and libmetal on the R5 side.
   That is a general message bus; the uScope's needs are a doorbell and a
   block of shared memory, so the firmware and the kernel module implement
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
   where it is at run time. The cost is the mailbox handshake, and the 1 MiB
   cap that comes from CMA's alignment.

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

C for the drivers, C++ for the rest
   The drivers are thin register code, easiest to read in C next to the
   BSP's. The event loop and the application get C++ for types and
   templates (typed request handlers, compile-time size checks), without the
   parts that need a runtime: exceptions, RTTI, the heap.
