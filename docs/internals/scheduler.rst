The two cores and the scheduler
===============================

The two R5 cores split the real-time work:

* **R5_0 runs periodic tasks** on a 1 ms tick from TTC3: control loops at
  1, 10 or 100 ms, housekeeping. Its application is ``src/app/r5_0.cpp``.
* **R5_1 is the foreground**: it only reacts to interrupts from the PL. Its
  application is ``src/app/r5_1.cpp``.

On both, the event loop (:doc:`event_loop`) is the background: between
interrupts it serves Linux's messages. CMake builds each core's ELF from its
own application file (``src/app/r5_<core>.cpp``) and the common code.

The timer
---------

Of the four triple timer counters, Linux's device tree claims three:

.. list-table::
   :header-rows: 1

   * - TTC
     - Base
     - GIC IDs
     - In the Linux device tree
   * - TTC0
     - ``0xFF110000``
     - 68–70
     - ``cdns,ttc``, the fan's PWM (``pwm-fan``)
   * - TTC1
     - ``0xFF120000``
     - 71–73
     - ``cdns,ttc``, bound to the Cadence PWM driver
   * - TTC2
     - ``0xFF130000``
     - 74–76
     - ``uio``, a leftover of the OpenAMP/libmetal design
   * - TTC3
     - ``0xFF140000``
     - 77–79
     - absent

TTC3 is enabled in the hardware design (``pcw.dtsi``), released from reset by
the boot code (``RST_LPD_IOU2``) and clocked at 100 MHz from LPD_LSBUS, but
the lopper-generated Linux device tree leaves it out: Linux never touches
it, and no device tree change is needed. ``src/hal/ttc.cpp`` uses its 32-bit
counters without the prescaler:

.. list-table::
   :header-rows: 1

   * - Counter
     - Mode
     - Use
   * - 0
     - interval, ``counts - 1`` = 99 999
     - the 1 ms tick, interrupt 77
   * - 1
     - free-running
     - the timestamp, ``ttc_now()``: 10 ns per count, wraps every 42.9 s
   * - 2
     - —
     - unused

The interrupt is level-sensitive; reading the counter's interrupt register
clears it, so the driver's handler reads it before calling the tick. The
MPU's ``0xFF000000`` Device region already covers TTC3.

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
   ``offset_ms``. Any period works; the offset spreads slow tasks over
   different ticks, so a 10 ms and a 100 ms task do not both land on the tick
   where the 1 ms one runs. At most ``max_tasks`` (16), registered before
   ``start()``.

``start(priority)``
   Sets up the GIC (``gic_init()``; the event loop calls it again, which
   only rewrites the same settings) and TTC3. The tasks run
   once ``EventLoop::run()`` enables IRQs. The tick's priority, ``0x80``, is
   above the IPI interrupt's, so a tick that is pending at the same time as
   a message is served first.

On every tick, in the interrupt:

#. timestamp the start of the tick;
#. for each task in registration order: if it is due, run it between two
   timestamps and record the duration;
#. record the duration of the whole tick; if it took a whole period or more,
   count an **overrun**.

Where tasks run
~~~~~~~~~~~~~~~

In IRQ mode, with IRQs masked, so they are never interrupted, and they run
before any IPI message is served. Consequences:

* Everything due in one tick must finish within the tick. A task that runs
  long delays the next tick; the overrun counter shows it.
* Tasks run on the IRQ stack, which is 8 KiB on R5_0 (1 KiB on R5_1):
  ``-Wl,--defsym=_IRQ_STACK_SIZE=0x2000`` for core 0 only. Only the System
  stack is guarded (see :doc:`crashes`): keep task stacks well within it.
* No ``printf`` in tasks: the log has a single writer, the background.
* Floating point is fine: the IRQ entry saves ``d0``–``d7``, ``FPSCR`` and
  ``FPEXC``, and compiled code preserves ``d8``–``d15``.

The alternative, one counter per rate with nested interrupts so that a 1 ms
tick preempts a long 100 ms task, would need nesting support in the IRQ
entry and the dispatcher, and a stack per level. It is only worth it if a
slow task must run longer than a tick.

Timing
~~~~~~

Durations are in timestamp counts of 10 ns; ``ttc_counts_to_us()`` and
``ttc_counts_to_ns()`` convert them. Safe to call from the background:

``task_stats(i)``
   ``runs``, ``last`` and ``max`` duration of task ``i``, named
   ``task_name(i)``.

``tick_stats()``
   The same for whole ticks: all the tasks due in one tick together.

``overruns()``
   Ticks that took a whole period or more.

``reset_stats()``
   Clears them all, e.g. to measure the worst case of one phase of operation.

The tick updates the statistics in its interrupt; the getters copy them with
IRQs masked, so the three fields always belong to the same run. The timing
includes the tasks themselves, not the IRQ entry and the GIC dispatch before
them (a few hundred nanoseconds).

Placement
~~~~~~~~~

With ``R5_DDR=ON``, most of the interrupt path stays in ATCM: the vector
table and ``IRQHandler`` (``asm_vectors.S``), ``IRQInterrupt``
(``vectors.c``), the TTC handler and the scheduler's tick, via ``TCM_CODE``
and the ``.tcm_text`` output section. The GIC dispatcher (``gic.c``) is not
marked and runs from the cached DDR carve-out. The
tasks themselves, and the data they use, should be marked ``TCM_CODE`` and
``TCM_DATA`` too (see :doc:`memory`), and so should R5_1's PL interrupt
handlers.

The foreground core
-------------------

R5_1 takes its PL interrupt on its own FIQ: Vivado's "RPU legacy" signal
``nfiq1_lpd_rpu`` is wired to R5_1's nFIQ pin (``nfiq0_lpd_rpu`` to R5_0's),
bypassing both GICs, so Linux never sees it and no device tree entry is
needed (``src/hal/fiq.h``):

.. code-block:: cpp

   fiq_connect(on_pl_event, &state);   // replaces panic's "unexpected exception"
   fiq_enable();                       // cpsie f: masked from reset

* **Active low, level-sensitive.** The PL holds nFIQ low until the handler
  has serviced the source, usually by writing a register of the PL design
  over LPD-PL (``0x80000000`` up, mapped by the MPU). A source the handler
  does not clear makes the core re-enter the handler endlessly.
* **One source.** nIRQ shares the core's IRQ input with the GIC, so in
  practice there is one legacy line per core; several PL sources would be
  combined in the PL, and the handler would read which one fired.
* **It pre-empts everything.** FIQ interrupts IRQ handlers (IPI) and the
  background. The handler must not touch what they share (no ``printf``,
  no IPI, nothing of the event loop's) unless both sides mask FIQ around it
  (``fiq_disable()``; ``irq_disable()`` only masks IRQ).
* **Fast and in TCM.** No interrupt controller to acknowledge: the entry is
  ``FIQHandler`` and ``FIQInterrupt``, both in ATCM, then the handler. The
  entry saves ``d0``–``d7``, ``FPSCR`` and ``FPEXC`` like the IRQ entry, so
  the handler may use floating point. It runs on the 1 KiB FIQ stack.

Tested on the board with a FIQ handler that only counted: ``sampling_sync``
of a test design (a 10 ns pulse every 3 µs, 333 kHz) on
``nfiq1_lpd_rpu``, inverted in the PL, came in at the full rate within the
accuracy of a hand-timed 10 s window, with the background still answering
messages. A bare pulse can still be missed if it ends while the core is in a
long instruction (a device access, the FPU save) or has FIQ masked; a real
design latches the event in a PL interrupt controller that holds nFIQ until
the handler acknowledges it.

Other PL interrupts can still come through the RPU GIC, as IDs 121–128
(``pl_ps_irq0[7:0]``) and 136–143 (``pl_ps_irq1[7:0]``); ``pl_ps_irq0[0]``
(121) is ``ucube_lkm``'s. R5_1 connects them like any other, e.g.
``pl_ps_irq0[1]``:

.. code-block:: cpp

   gic_init();
   gic_connect(122, on_adc_ready, &state, 0x40);
   gic_enable(122);
   loop.run();             // enables IRQs

``gic_connect()`` routes the interrupt to the calling core only
(``GICD_ITARGETSR``), and each core only touches the interrupts it connects,
so the two cores share the RPU's one distributor without stepping on each
other (see :doc:`interrupts`).
