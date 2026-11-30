Limitations
===========

The window needs the remoteproc hook
   ``ucube_lkm`` sends a core its window from a remoteproc start hook, found
   through ``ucube,rproc`` in the device tree (see :doc:`shared_memory`). If
   the property is missing, or the remoteproc driver has not probed when the
   module loads, the module warns and sends the window only at load: a core
   started or restarted later gets none until the module is reloaded.

A crashed core cannot be stopped
   Once ``ucube_lkm`` has reported a crash, remoteproc refuses ``stop`` for
   that core: restart it with a recovery, with its firmware file still in
   ``/lib/firmware``. A recovery that fails leaves the core unusable until
   Linux reboots (see :doc:`crashes`).

Only the System stack is guarded
   The unmapped memory below BTCM catches the System stack overflowing. The
   IRQ, Supervisor, Abort, FIQ and Undefined stacks sit above it, unguarded:
   an IRQ handler or scheduler task overflowing its stack runs into the top
   of the System stack unnoticed.

Periodic tasks share one tick
   The scheduler runs every task due in a tick from the same interrupt, one
   after the other, without preemption: a task longer than a tick delays the
   next one (counted as an overrun) rather than being preempted by it (see
   :doc:`scheduler`).

Parsing floating point stops the core
   ``strtod``, ``atof`` and ``scanf("%f")`` need the allocator and end in
   ``abort()`` (see :doc:`runtime`). Formatting floating point with
   ``printf`` works.

No time source
   ``time()``, ``clock()`` and ``gettimeofday()`` fail. Use ``ttc_now()`` on
   R5_0 for timestamps.

Logging from the background only
   ``printf`` and friends must not be called from interrupt handlers or
   scheduler tasks (see :doc:`runtime`).

No feedback on a refused window
   If the firmware refuses a window, Linux is not told: requests are then
   answered without running their handler.

Split mode only
   Lockstep mode is not supported: the linker scripts, the crash record
   addresses and the per-core IPI channels assume split mode.

Peripheral registers are wide open
   The MPU keeps the R5 out of DDR (except the shared memory window and,
   with ``R5_DDR=ON``, its own carve-out), OCM and the other core's TCM, but
   maps all FPD and LPD peripheral registers, clock and reset controllers
   included: a bug writing there can still disturb the rest of the system.
