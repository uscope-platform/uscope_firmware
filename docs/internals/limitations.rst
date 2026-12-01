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
   that core: restart it with a recovery instead (see :doc:`crashes`).

Only the System stack is guarded
   The unmapped memory below BTCM catches the System stack overflowing,
   scheduler tasks included. The IRQ, Supervisor, Abort, FIQ and Undefined
   stacks sit above it, unguarded: an IRQ handler overflowing its stack runs
   into the top of the System stack unnoticed.

Periodic tasks share one tick
   The scheduler runs every task due in a tick from the same interrupt, one
   after the other, without preemption: a task longer than a tick delays the
   next one (counted as an overrun) rather than being preempted by it (see
   :doc:`scheduler`).

The watchdog cannot report every hang
   With ``WDT_ACTION_IRQ``, code stuck with IRQs masked, or in an interrupt
   handler of the watchdog's priority (``0x40``) or higher, never lets the
   watchdog's interrupt in: the core hangs without a crash record.
   ``WDT_ACTION_RESET`` catches it, without a record (see :doc:`watchdog`).

A stalled R5_1 has no crash record
   R5_0 reports R5_1's stall to Linux, but cannot see where R5_1 was stuck:
   no ``pc``, only its heartbeat counts. Nothing puts the PL in a safe state
   unless the application gives ``supervise_r5_1()`` an ``on_stall`` handler
   that does (see :doc:`watchdog`).

R5_1 is watched only while R5_0 runs
   R5_1 has no watchdog of its own: while R5_0 is stopped or crashed, nobody
   watches R5_1.

Parsing floating point stops the core
   ``strtod``, ``atof`` and ``scanf("%f")`` need the allocator and end in
   ``abort()`` (see :doc:`runtime`). Formatting floating point with
   ``printf`` works.

Wall-clock time to the second only
   ``time()`` and ``gettimeofday()`` read the RTC Linux keeps: whole seconds,
   and the time jumps when Linux corrects it. ``clock()`` fails. Use
   ``ttc_now()`` on R5_0 to measure time.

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
