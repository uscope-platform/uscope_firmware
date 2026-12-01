Crashes
=======

When the firmware cannot go on, whether from a CPU fault, a stack overflow,
``abort()``, ``exit()``, a failed ``assert()``, a pure virtual call or an
expired watchdog, it ends in one place, ``panic()`` (``src/runtime/panic.c``). The core stops,
and leaves two traces Linux can read: a **crash record** in its TCM and a
**report** in the log area of its shared memory window.

What ends in ``panic()``
------------------------

.. list-table::
   :header-rows: 1
   :widths: 8 32 60

   * - Code
     - Reason
     - Comes from
   * - 1
     - undefined instruction
     - the CPU's undefined instruction exception
   * - 2
     - prefetch abort
     - fetching an instruction failed (MPU, bus error)
   * - 3
     - data abort
     - a load or store failed (MPU, bus error, alignment)
   * - 4
     - stack overflow
     - a data abort just below the System stack (below)
   * - 5
     - ``abort()``
     - ``abort()``, defined in ``syscalls.c``
   * - 6
     - ``exit()``
     - ``exit()``, ``_exit()``, or ``main()`` returning (``xil-crt0.S`` calls
       ``exit()`` then)
   * - 7
     - assertion failed
     - ``assert()`` in a build without ``NDEBUG`` (newlib's
       ``__assert_func``)
   * - 8
     - pure virtual function called
     - ``__cxa_pure_virtual``: a virtual call on an object under construction
       or already destroyed
   * - 9
     - unexpected exception
     - SVC, or a FIQ nothing connected (an application connects FIQ to its PL
       interrupt handler with ``fiq_connect()``)
   * - 10
     - watchdog expired
     - the event loop did not go round within the watchdog's timeout
       (:doc:`watchdog`); the record holds where it was interrupted

The CPU exceptions reach ``panic.c`` through the BSP's exception table:
``panic_init()`` registers its handlers with ``Xil_ExceptionRegisterHandler()``
(see :doc:`startup`). It is a constructor, run before ``main()``, so a crash in
a global constructor or early in ``main()`` is caught too.

What ``panic()`` does
---------------------

#. Masks IRQ and FIQ. A second panic, e.g. a fault while reporting, stops at
   once without overwriting the first record.
#. Fills the **crash record**, writing its magic last.
#. Writes the **report** to the log area, if there is a window.
#. Sends Linux an ``IPI_MSG_CRASH`` message with the crash record.
#. Stops: masks interrupts and sleeps in ``wfi`` forever.

Before it stops, it sends Linux an ``IPI_MSG_CRASH`` message carrying the
crash record (below). ``ucube_lkm`` then:

* logs it in dmesg:

  .. code-block:: text

     ucube_lkm ...: R5_0 crashed: stack overflow
     ucube_lkm ...:   pc 0x000010a2  lr 0x000010a7  sp 0x00020938  cpsr 0x6000003f  fsr 0x0000080d  far 0x00020938

* reports it to remoteproc: ``/sys/class/remoteproc/remoteproc<n>/state``
  reads ``crashed``;
* fails ``read()`` (``EIO``) and ``poll()`` (``POLLERR``) on
  ``/dev/uscope_shm_<core>``, also for a caller already waiting, until the
  core is started again.

The R5 remoteproc driver has recovery disabled, so the core stays stopped,
its crash record readable. remoteproc does not ``stop`` a crashed core; to
restart it, trigger a recovery, which reloads the firmware:

.. code-block:: console

   $ echo recover | sudo tee /sys/kernel/debug/remoteproc/remoteproc0/recovery

Or let remoteproc restart a crashed core by itself:

.. code-block:: console

   $ echo enabled | sudo tee /sys/class/remoteproc/remoteproc0/recovery

Either way the new run gets its window and the device works again.

The crash record
----------------

The last 32 bytes of BTCM:

.. list-table::
   :header-rows: 1

   * - Core
     - R5 address
     - Linux address
   * - R5_0
     - ``0x2FFE0``
     - ``0xFFE2FFE0``
   * - R5_1
     - ``0x2FFE0``
     - ``0xFFEBFFE0``

.. list-table::
   :header-rows: 1
   :widths: 10 12 78

   * - Offset
     - Field
     - Content
   * - ``+0``
     - ``magic``
     - ``0x48535243`` (``"CRSH"``) once the record is complete
   * - ``+4``
     - ``reason``
     - the code in the table above
   * - ``+8``
     - ``pc``
     - CPU exceptions: the faulting instruction. Others: the return address
       of the call that panicked (``abort()``'s caller, for instance)
   * - ``+12``
     - ``cpsr``
     - the status register of the failing context: its mode in bits 4:0,
       Thumb state in bit 5
   * - ``+16``
     - ``lr``
     - the link register of the failing context
   * - ``+20``
     - ``sp``
     - the stack pointer of the failing context
   * - ``+24``
     - ``fsr``
     - aborts: the fault status register (``DFSR`` or ``IFSR``), else 0
   * - ``+28``
     - ``far``
     - aborts: the fault address register (``DFAR`` or ``IFAR``), else 0

It works with or without a window. Linux can read it while remoteproc keeps
the core powered, which it does after a crash (``state`` stays
``running``):

.. code-block:: console

   $ for a in 0xFFE2FFE0 0xFFE2FFE4 0xFFE2FFE8 0xFFE2FFEC 0xFFE2FFF0 \
              0xFFE2FFF4 0xFFE2FFF8 0xFFE2FFFC; do sudo devmem2 $a w | tail -1; done

``panic_init()`` clears the magic at boot.

Getting the failing context
~~~~~~~~~~~~~~~~~~~~~~~~~~~

For a CPU exception the core is in the exception's mode (Abort, Undefined),
and the failing code's registers belong to another one:

* ``pc``: the BSP's exception entries store the faulting instruction's
  address in ``DataAbortAddr`` (``lr - 8``), ``PrefetchAbortAddr``
  (``lr - 4``) and ``UndefinedExceptionAddr`` (``lr - 4``). For an undefined
  16-bit Thumb instruction the instruction is 2 bytes after the recorded
  address.
* ``cpsr``: the exception mode's ``SPSR``, a copy of the interrupted
  context's status register.
* ``sp``, ``lr``: banked per mode. ``banked_sp_lr()`` switches to the mode in
  ``SPSR`` bits 4:0 (System for User, which shares them), reads ``sp`` and
  ``lr``, and switches back, with interrupts masked.

  Its inline assembly pins every operand to ``r0``–``r4``, which are not
  banked in any mode.
* ``fsr``, ``far``: read from CP15 (``DFSR``/``DFAR`` for data aborts,
  ``IFSR``/``IFAR`` for prefetch aborts).

``panic_interrupted()``, called from an IRQ handler (the watchdog's), records
the interrupted context the same way: ``cpsr`` from the IRQ mode's ``SPSR``,
``sp`` and ``lr`` banked, and ``pc`` from the ``lr`` that ``IRQHandler``
pushed, minus 4. That frame is at the top of the IRQ stack, or, when the
interrupt preempted code run through ``irq_run_nested()`` (a scheduler task),
just below ``irq_nest_top``, the IRQ stack pointer ``irq_run_nested()`` left
for it.

The SVC and FIQ handlers record no ``pc``: the BSP's entries for them do not
save it.

The report
----------

``panic()`` writes a few lines to the log area. For example, a stack
overflow in Thumb code running in System mode:

.. code-block:: text

   *** R5_0 PANIC: stack overflow
       pc 0x000010a2  lr 0x000010a7  sp 0x00020938  cpsr 0x6000003f
       fault status 0x0000080d  address 0x00020938 (write)

followed, for ``exit()`` and failed assertions, by a detail line
(``exit status 0``, ``main.cpp:42 serve(): n < 8``). The core number comes
from ``MPIDR``.

The report is written from the exception context, so it may interleave with
a line the background was writing. Without a window, the crash record is the
only trace.

Stack overflow
--------------

The System stack, which ``main()`` and everything it calls use, is the first
thing in BTCM: its bottom, ``_stack_end``, is ``0x20000`` (see
:doc:`memory`). Below it are the 64 KiB between ATCM and BTCM, which the MPU
does not map. That hole is the stack's guard:

* the first write past the bottom of the stack, at any address down to
  ``0x10000``, raises a data abort, whatever the size of the stack frame;
* nothing of the firmware's lies between the stack and the hole, so nothing
  is overwritten first.

The data abort handler compares ``DFAR`` with ``_stack_end``: an address in
the 64 KiB below it is reported as a **stack overflow**, anything else as a
data abort (but see `Expected data aborts`_ below). The handler runs in
Abort mode on its own stack, so the overflowed stack does not get in the way.

Only the System stack is guarded: the other mode stacks sit above it, and an
overflowing IRQ stack would run into the top of the System stack unnoticed
(see :doc:`limitations`).

Expected data aborts
--------------------

Some data aborts are not crashes, e.g. reading memory another processor can
power off. Code that expects one registers a **fixup** with
``panic_set_data_abort_fixup(fixup)`` (``panic.h``). For every data abort,
the handler first calls ``fixup(pc, far)``, with the faulting instruction and
the address it accessed:

* it returns 0: a crash, as usual;
* it returns an address: the handler overwrites the ``lr`` that
  ``DataAbortHandler`` saved at the top of the Abort stack, so that its
  return (``lr - 8``) lands there instead of retrying the faulting
  instruction.

``panic.c`` knows nothing else about it. The fixup runs inside the data abort
handler: it must only compare, never access anything that could abort again.
One fixup at a time.

The only user is R5_0's supervisor, which reads R5_1's heartbeat and crash
record in R5_1's TCM, which remoteproc can power off at any moment (see
:doc:`watchdog`). It reads them with ``probe_read32(addr, &value)``, a
naked function of a few instructions in ``src/core/supervisor.cpp``: the
compiler adds nothing, so its first instruction, at the function's own
address, is the only load. Its fixup returns ``probe_read32_fault``, so the
read returns ``false``, only for exactly that fault: the faulting instruction
is the first of ``probe_read32``, and the address is in R5_1's heartbeat or
crash record (``0xFFEBFFC0``–``0xFFEBFFFF``). Any other fault, in the probe or
not, is a crash.

It only helps if the bad read aborts. A read of powered-off memory could in
principle hang the bus instead: that is why the supervisor checks the power
state first, so the race window is a few cycles.

