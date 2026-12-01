Scheduler and PL interrupts
===========================

* **R5_0 runs periodic tasks** on a 1 ms tick (``src/app/r5_0.cpp``).
* **R5_1 is the foreground**: it reacts to interrupts from the PL
  (``src/app/r5_1.cpp``).

On both, the event loop (:doc:`event_loop`) is the background and serves
Linux's messages between interrupts. CMake builds each core from its own
application file, ``src/app/r5_<core>.cpp``, plus the common code.

The timer
---------

The tick comes from TTC3 (``0xFF140000``, GIC IDs 77–79), which Linux does
not use. It is clocked at 100 MHz. ``src/hal/ttc.cpp`` uses its 32-bit
counters without the prescaler:

.. list-table::
   :header-rows: 1

   * - Counter
     - Mode
     - Use
   * - 0
     - interval (99 999)
     - the 1 ms tick, interrupt 77
   * - 1
     - free-running
     - the timestamp, ``ttc_now()``: 10 ns per count, wraps every 42.9 s
   * - 2
     - —
     - unused

The scheduler
-------------

``uscope::Scheduler`` (``src/core/scheduler.hpp``) is a cyclic executive:

.. code-block:: cpp

   uscope::EventLoop loop;
   uscope::Scheduler sched;

   sched.add_task(current_loop, 1, &state, 0, "current");     // every 1 ms
   sched.add_task(speed_loop, 10, &state, 1, "speed");        // every 10 ms
   sched.add_task(housekeeping, 100, &state, 5, "housekeeping");
   sched.start();
   loop.run();

``add_task(task, period_ms, ctx, offset_ms, name)``
   Runs ``task(ctx)`` every ``period_ms`` ticks, first at tick
   ``offset_ms``. Use the offset to put slow tasks on different ticks. At
   most ``max_tasks`` (16), registered before ``start()``.

``start(priority)``
   Starts the tick. The tasks run once ``EventLoop::run()`` enables IRQs.
   The tick's priority, ``0x80``, is above the IPI interrupt's.

On every tick, the scheduler runs each due task in registration order,
timing each one and the whole tick. A tick that takes a whole period or more
counts as an **overrun**.

Where tasks run
~~~~~~~~~~~~~~~

In the tick interrupt, but in System mode with IRQs unmasked
(``irq_run_nested()``, ``src/hal/irq_nested.S``): an interrupt of a higher
priority than the tick's preempts a task; the tick itself and anything at
its priority or below wait. Tasks run before any IPI message is served.

* Everything due in one tick must finish within the tick, or the next tick
  is late (an overrun).
* Tasks run on the System stack, below the frame of the background they
  interrupted, so a task's stack overflow is caught (see :doc:`crashes`).
* A task's time includes any interrupt that preempted it.
* No ``printf`` in tasks: the log has a single writer, the background.
* Floating point is fine: the IRQ entry saves the FPU registers.

Timing
~~~~~~

Durations are in timestamp counts of 10 ns; ``ttc_counts_to_us()`` and
``ttc_counts_to_ns()`` convert them. Safe to call from the background:

``task_stats(i)``
   ``runs``, ``last`` and ``max`` duration of task ``i``, named
   ``task_name(i)``.

``tick_stats()``
   The same for whole ticks.

``overruns()``
   Ticks that took a whole period or more.

``reset_stats()``
   Clears them all.

Placement
~~~~~~~~~

With ``R5_DDR=ON``, the IRQ entry, the TTC handler and the scheduler's tick
stay in ATCM; the GIC dispatcher runs from DDR. Mark the tasks and their
data ``TCM_CODE`` and ``TCM_DATA`` (see :doc:`memory`), and R5_1's PL
interrupt handlers too.

The foreground core
-------------------

R5_1 takes its PL interrupt on its FIQ: the PL drives ``nfiq1_lpd_rpu``
(Vivado's "RPU legacy" interrupt), which goes straight to R5_1's nFIQ pin,
bypassing the GICs and Linux (``src/hal/fiq.h``):

.. code-block:: cpp

   fiq_connect(on_pl_event, &state);
   fiq_enable();

* **Active low, level-sensitive.** The PL holds nFIQ low until the handler
  has serviced the source, usually by writing a register of the PL design
  over LPD-PL (``0x80000000`` up). A source the handler does not clear makes
  the core re-enter the handler endlessly.
* **One line per core.** Several PL sources are combined in the PL, and the
  handler reads which one fired.
* **It pre-empts everything**, IRQ handlers included. The handler must not
  touch what the IRQ side or the background uses (no ``printf``, no IPI)
  unless both mask FIQ around it (``fiq_disable()``; ``irq_disable()`` only
  masks IRQ).
* The FIQ entry is in ATCM and saves the FPU registers. The handler runs on
  the 1 KiB FIQ stack.
* **R5_0 watches R5_1** (see :doc:`watchdog`): a handler that never
  returns, or a source never cleared, starves R5_1's event loop, and R5_0
  reports the stall. The handler can count its interrupts in the heartbeat
  with ``heartbeat_irq()``.

Other PL interrupts can come through the RPU GIC, as IDs 121–128
(``pl_ps_irq0[7:0]``) and 136–143 (``pl_ps_irq1[7:0]``). ``pl_ps_irq0[0]``
(121) is ``ucube_lkm``'s:

.. code-block:: cpp

   gic_init();
   gic_connect(122, on_adc_ready, &state, 0x40);
   gic_enable(122);
   loop.run();             // enables IRQs

``gic_connect()`` routes the interrupt to the calling core only (see
:doc:`interrupts`).
