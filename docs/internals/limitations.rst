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

Faults stop the core silently
   Undefined instructions, aborts, SVCs and FIQs end in the BSP's handlers,
   which loop forever. Linux only notices that the core stopped answering. A
   fault record written to the mailbox or the window, followed by a doorbell,
   would make faults visible.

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

Cacheable DDR is incoherent
   The MPU maps all of DDR_LOW write-back cacheable. The firmware itself never
   touches DDR outside the window, but application code that does must
   maintain the cache by hand (see :doc:`memory`).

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
