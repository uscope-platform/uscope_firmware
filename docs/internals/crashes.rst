Crashes
=======

When the firmware cannot go on, whether from a CPU fault, a stack overflow,
``abort()``, ``exit()``, a failed ``assert()`` or a pure virtual call, it
ends in one place, ``panic()`` (``src/runtime/panic.c``). The core stops,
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

The CPU exceptions reach ``panic.c`` through the BSP's exception table:
``panic_init()`` registers its handlers with
``Xil_ExceptionRegisterHandler()``, replacing the BSP's defaults, which
looped forever (see :doc:`startup`). ``panic_init()`` is a constructor
(``__attribute__((constructor))``), run by ``__libc_init_array`` before
``main()``, so even a crash in a global constructor or early in ``main()`` is
caught.

``exit()`` is defined by the firmware too: there is nothing to exit to, and
newlib's version would bring in its exit-time stdio cleanup.

What ``panic()`` does
---------------------

#. Masks IRQ and FIQ. A second panic, e.g. a fault while reporting, stops at
   once without overwriting the first record.
#. Fills the **crash record**, writing its magic last.
#. Writes the **report** to the log area, if there is a window.
#. Stops: masks interrupts and sleeps in ``wfi`` forever.

It does not ring Linux. A doorbell would look like the answer to whatever
request Linux was waiting for. Linux sees the core stop answering;
``shm_echo``, for one, prints the log when its request times out.

The crash record
----------------

The last 32 bytes of BTCM, in their
own linker region (``CRASH``) and section (``.crash_record``), pinned by an
assertion in ``r5_sections.ld``:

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

It works with or without a window: TCM is always there, and Linux can read it
while remoteproc keeps the core powered, which it does after a crash
(``state`` stays ``running``):

.. code-block:: console

   $ for a in 0xFFE2FFE0 0xFFE2FFE4 0xFFE2FFE8 0xFFE2FFEC 0xFFE2FFF0 \
              0xFFE2FFF4 0xFFE2FFF8 0xFFE2FFFC; do sudo devmem2 $a w | tail -1; done

``panic_init()`` clears the magic at boot; remoteproc also zeroes the region
when it loads an image.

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

  Its inline assembly pins every operand to ``r0``–``r4``. ``sp`` and ``lr``
  are banked in every mode, and ``r8``–``r12`` in FIQ mode, so they change
  meaning at the mode switch. An earlier version let the compiler choose, and
  it kept the saved status register in ``lr``: the "switch back" then loaded
  the *other* mode's ``lr`` into the status register, and the core stayed in
  the failing context's mode. The report then ran on that context's stack,
  which works after a stray write but not after a stack overflow: the first
  push faulted again, endlessly, with no report and no crash record. Whether
  it happened depended on register allocation, so unrelated code changes made
  it come and go.
* ``fsr``, ``far``: read from CP15 (``DFSR``/``DFAR`` for data aborts,
  ``IFSR``/``IFAR`` for prefetch aborts).

The SVC and FIQ handlers record no ``pc``: the BSP's entries for them do not
save it, and neither is expected to happen.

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

It is formatted by a small line builder in ``panic.c``, not ``printf``:
printing hex and decimal numbers is all a crash report needs, and the crash
path must not pull the 6.5 KB formatter into firmware that does not use it.
The whole crash path costs about 1.5 KB.

The log is written from the exception context, which breaks its
single-writer rule if the background was in the middle of a write; the
report may then interleave with that line. Without a window, the report is
counted as lost, and the crash record is the only trace.

Stack overflow
--------------

The System stack, which ``main()`` and everything it calls use, is the first
thing in BTCM: its bottom, ``_stack_end``, is ``0x20000`` (see
:doc:`memory`). Below it are the 64 KiB between ATCM and BTCM, which the MPU
does not map. That hole is the stack's guard:

* the first write past the bottom of the stack, at any address down to
  ``0x10000``, raises a precise data abort, so a stack frame of any size is
  caught, not only frames that happen to touch a small guard;
* nothing of the firmware's lies between the stack and the hole, so nothing
  is overwritten first;
* it costs no memory and no MPU region.

The data abort handler compares ``DFAR`` with ``_stack_end``: an address in
the 64 KiB below it is reported as a **stack overflow**, anything else as a
data abort. The handler runs in Abort mode on its own stack, so the
overflowed stack does not get in the way.

The first version of the guard was a 32-byte no-access MPU region between
``.bss`` and the stack. The crash test showed why that is not enough: a
function with a 264-byte frame writes only at the top and the bottom of it,
so the overflow stepped over the 32 bytes, ran through ``.bss`` and
``.data``, past the end of BTCM into DDR, then the R5's addresses went out
to Linux's memory, which the MPU mapped at the time, and Linux hung. The
stacks were moved, and the MPU no longer maps DDR (:doc:`memory`), so even
an overflow that did escape would only fault.

Only the System stack is guarded: the other mode stacks sit above it, and an
overflowing IRQ stack would run into the top of the System stack unnoticed
(see :doc:`limitations`).
