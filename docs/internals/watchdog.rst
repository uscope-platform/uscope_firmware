Watchdog
========

R5_0 runs the **LPD system watchdog** (Cadence SWDT, ``0xFF150000``, GIC
ID 84), in the RPU's power domain. The register map is
``src/regs/wdt.hpp`` (both blocks), the driver ``src/hal/wdt.cpp``.

Linux's ``cdns-wdt`` driver may bind to it as well, and then:

* also gets its interrupt, and logs
  ``cdns-wdt ff150000.watchdog: Watchdog timed out`` on every expiry;
* keeps its clock on;
* reprograms it if anything opens its device, ``/dev/watchdog1`` on the
  KV260. ``/dev/watchdog`` and ``/dev/watchdog0`` are the FPD watchdog
  (``0xFD4D0000``), Linux's own; ``ls -l /sys/class/watchdog/*/device``
  shows which is which.

So that nothing opens it, ``meta-uscope-k26`` installs a udev rule,
``83-rpu-watchdog.rules``, that removes the LPD watchdog's device node,
matched by its device (``ff150000.watchdog``), not its number. The driver
stays bound. This stops applications, not root: root can still recreate the
node or write the registers directly.

Use
---

The event loop runs it (:doc:`event_loop`):

.. code-block:: cpp

   uscope::EventLoop loop;

   loop.set_watchdog(100);                     // 100 ms, panic on expiry
   // loop.set_watchdog(100, WDT_ACTION_RESET); // or: the PMU's reset
   sched.start();
   loop.run();

``run()`` starts it before enabling IRQs, logs
``watchdog: <timeout> us, on expiry panic`` (or ``PMU reset``), then kicks it
every time the loop wakes from ``wfe``. The loop only wakes on interrupts,
so something must interrupt more often than the timeout: on R5_0, the
scheduler's 1 ms tick. R5_0 uses 100 ms (``watchdog_ms`` in
``src/app/r5_0.cpp``).

It expires when the loop stops going round:

* a message handler that hangs or runs longer than the timeout;
* a scheduler task that hangs, or tasks and interrupt handlers that keep
  the core busy for longer than the timeout, starving the loop.

On expiry
---------

Chosen with ``set_watchdog()``'s ``action``:

.. list-table::
   :header-rows: 1
   :widths: 22 78

   * - Action
     - What happens
   * - ``WDT_ACTION_IRQ`` (default)
     - The watchdog's interrupt calls ``panic_interrupted(PANIC_WATCHDOG)``:
       crash record, log report and ``IPI_MSG_CRASH`` as for any crash
       (:doc:`crashes`), reason 10, with the ``pc`` where the loop was
       interrupted: in the background, or in the scheduler task it
       preempted (its priority, ``0x40``, is above the tick's).
       remoteproc can recover the core. Needs IRQs unmasked: code stuck
       with IRQs masked, or in an interrupt handler of the same or a higher
       priority, never lets it in, and the core hangs without a report.
   * - ``WDT_ACTION_RESET``
     - The watchdog asserts its reset output to the PMU's error manager,
       which does what the PMU firmware is configured to do for an LPD SWDT
       error (often a system reset). Catches every hang, but leaves no crash
       record.

The counter keeps running while the core is halted: by a debugger, by
remoteproc stopping it, or after a panic. With ``WDT_ACTION_RESET`` that ends
in the PMU's reset once the timeout runs out. ``WDT_ACTION_IRQ`` only raises
an interrupt nobody takes.

Testing
-------

R5_0's test application answers a ``HANG`` request (type ``0x103``,
``src/app/r5_0.cpp``), which ``shm_echo`` in ``uscope_module`` sends:

.. code-block:: console

   $ ./shm_echo hang loop        # the request's handler spins: the event loop hangs
   $ ./shm_echo hang task 0      # the 1 ms task spins from its next run

Either way the watchdog expires 100 ms later and the core panics.
``shm_echo`` prints the report from the log: after its 1 s wait for a reply
that never comes (``loop``), or 0.5 s after the reply (``task``):

.. code-block:: text

   R5 log:
   R5 log: *** R5_0 PANIC: watchdog expired
   R5 log:     pc 0x...  lr 0x...  sp 0x...  cpsr 0x...1f

and ``ucube_lkm`` logs ``R5_0 crashed: watchdog expired`` in dmesg. ``cpsr``
ends in ``1f`` (System mode) in both cases. ``pc`` tells them apart: inside
``hang()`` for ``loop``, inside ``busy_task()`` for ``task``:

.. code-block:: console

   $ arm-none-eabi-addr2line -f -C -e build/uscope_firmware_r5_0.elf 0x<pc>

Recover the core as after any crash (see :doc:`crashes`).

The hardware
------------

A 24-bit down counter, clocked at 100 MHz (LPD_LSBUS, ``IOU_SLCR``
``WDT_CLK_SEL`` = 0, its reset value) through a prescaler. A restart (kick)
reloads it with ``(CRV << 12) | 0xFFF``; at zero it pulses its interrupt
and/or its reset output and sets ``STATUS.WDZ``. ``MODE``, ``CONTROL`` and
``RESTART`` only take writes that carry their key.

.. list-table::
   :header-rows: 1
   :widths: 15 10 75

   * - Register
     - Offset
     - Use
   * - ``MODE``
     - ``0x00``
     - ``WDEN`` (bit 0) on, ``RSTEN`` (1) reset output, ``IRQEN`` (2)
       interrupt, ``RSTLN`` (4–6) and ``IRQLN`` (7–8) pulse lengths;
       key ``0xABC`` in bits 12–23
   * - ``CONTROL``
     - ``0x04``
     - ``CLKSEL`` (0–1) prescaler 8, 64, 512 or 4096, ``CRV`` (2–13)
       restart value; key ``0x248`` in bits 14–25
   * - ``RESTART``
     - ``0x08``
     - write ``0x1999``: kick
   * - ``STATUS``
     - ``0x0C``
     - ``WDZ`` (bit 0): reached zero

``wdt_start()`` picks the smallest prescaler whose ``CRV`` reaches the
timeout, and rounds the timeout up to a whole ``CRV`` step of 4096 prescaled
counts:

.. list-table::
   :header-rows: 1

   * - Prescaler
     - Step
     - Longest timeout
   * - 8
     - 0.33 ms
     - 1.34 s
   * - 64
     - 2.6 ms
     - 10.7 s
   * - 512
     - 21 ms
     - 85.9 s
   * - 4096
     - 168 ms
     - 687 s

``wdt_timeout_us()`` returns the timeout actually set (100 ms becomes
100.27 ms). The interrupt is a 32-cycle pulse: ``wdt_start()`` makes GIC
ID 84 edge-triggered (``gic_set_edge()``), so the pulse is latched. Pulses
are 16 cycles for the reset and 32 for the interrupt.
``wdt_start()`` disables the watchdog before reprogramming it, so a new
firmware takes over one left running.
