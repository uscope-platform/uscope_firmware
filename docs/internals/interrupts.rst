Interrupts and doorbells
========================

The interrupt controller
------------------------

The RPU has its own interrupt controller, an Arm **PL390 GIC**, separate from
the APU's. Both R5 cores share it:

* one **distributor** at ``0xF9000000``, which decides which interrupts are
  enabled, their priorities and which core each one goes to;
* one **CPU interface** per core, both at ``0xF9001000``: the hardware banks
  them by core, so each core sees its own at the same address.

Interrupt IDs 0–15 are software-generated (SGIs), 16–31 per-core peripheral
interrupts (PPIs) and 32 upwards shared peripheral interrupts (SPIs), which
is where every ZynqMP peripheral, the IPI channels included, comes in.

``src/hal/gic.c`` is a small driver for it, written for this firmware.

Ownership
~~~~~~~~~

The distributor is shared, and the two cores boot and run independently. So
the driver never configures the distributor as a whole: no "disable
everything, reset every priority" at init, which would wipe out the other
core's interrupts. Each core only touches the registers of the interrupts it
connects, and routes those to itself. The only global write is enabling the
distributor (``GICD_CTLR = 1``), which is idempotent.

``gic_init()``
~~~~~~~~~~~~~~

#. Reads the number of interrupt lines from ``GICD_TYPER``
   (``(ITLinesNumber + 1) * 32``), capped at the handler table's 256 entries.
#. ``GICD_CTLR = 1``: the distributor forwards interrupts.
#. ``GICC_PMR = 0xF0``: this core's priority mask lets through every
   priority numerically below ``0xF0``.
#. ``GICC_CTLR = 1``: this core's CPU interface signals interrupts.
#. Registers ``gic_dispatch()`` as the IRQ handler in the BSP's exception
   table (``Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_IRQ_INT, ...)``).

IRQs stay masked in the CPU (``CPSR.I``) until ``irq_enable()``.

``gic_connect(id, handler, ctx, priority)``
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Connects one SPI. IDs below 32 and above the line count are refused.

#. Disables the interrupt (``GICD_ICENABLER``).
#. Stores ``handler`` and ``ctx`` in the handler table.
#. Sets its priority (``GICD_IPRIORITYR``, one byte per interrupt; 0 is the
   highest). ``GIC_PRIO_DEFAULT`` is ``0xA0``.
#. Routes it to this core only: ``GICD_ITARGETSR = 1 << R5_CORE``.
#. Clears a pending state left over from before (``GICD_ICPENDR``).

``gic_enable()`` / ``gic_disable()`` then set or clear its bit in
``GICD_ISENABLER`` / ``GICD_ICENABLER``. The trigger type
(``GICD_ICFGR``, level or edge) is left at its reset value; the IPI interrupts
are level-sensitive.

The IRQ path
~~~~~~~~~~~~

.. code-block:: text

   IRQ exception
     -> vector 0x18: IRQHandler (asm_vectors.S)
          saves r0-r3, r12, lr, d0-d7, FPSCR, FPEXC
       -> IRQInterrupt() (vectors.c)
         -> XExc_VectorTable[IRQ].Handler = gic_dispatch()
              loop:
                iar = GICC_IAR          acknowledge the highest-priority pending one
                id >= 1020 ? stop        spurious: nothing (left) to serve
                vectors[id].handler(ctx)
                GICC_EOIR = iar          end of interrupt
     <- restores, subs pc, lr, #4

``gic_dispatch()`` keeps reading ``GICC_IAR`` until it returns a spurious ID,
so interrupts that became pending while one was served are handled in the
same exception, without another entry and exit.

Handlers run in IRQ mode, on the 1 KiB IRQ stack, with IRQs masked: they are
never nested. They should be short; the event loop keeps its interrupt work to
counting doorbells.

IPI doorbells
-------------

The ZynqMP **inter-processor interrupt** (IPI) block lets each processor ring
others. It is organised in channels; each channel has its own register block
and its own GIC interrupt, and each channel is a bit in the others' masks.

.. list-table:: The channels involved
   :header-rows: 1

   * - Channel
     - Registers
     - GIC interrupt
     - Mask bit
     - Owner
   * - 1
     - ``0xFF310000``
     - 65
     - bit 8
     - R5_0
   * - 2
     - ``0xFF320000``
     - 66
     - bit 9
     - R5_1
   * - 7
     - ``0xFF340000``
     - (APU GIC)
     - bit 24 (``IPI_LINUX``)
     - Linux (``ucube_lkm``)

The full set of channel bits on ZynqMP is ``0x0F0F0301``: channel 0 (bit 0),
1–2 (bits 8–9), 3–6 (bits 16–19) and 7–10 (bits 24–27).

The pairing must match the uScope node's mailboxes in the device tree, which
the kernel module uses:

.. code-block:: text

   mboxes = <&{/axi/ipi@ff340000/child@ff310000} 0>,
            <&{/axi/ipi@ff340000/child@ff310000} 1>,
            <&{/axi/ipi@ff340000/child@ff320000} 0>,
            <&{/axi/ipi@ff340000/child@ff320000} 1>;
   mbox-names = "tx_0", "rx_0", "tx_1", "rx_1";

Registers
~~~~~~~~~

Per channel, as used by ``src/hal/ipi.c``:

.. list-table::
   :header-rows: 1
   :widths: 15 10 75

   * - Register
     - Offset
     - Meaning
   * - ``TRIG``
     - ``0x00``
     - Write a mask: ring those channels.
   * - ``OBS``
     - ``0x04``
     - Bits of the channels we rang that have not acknowledged yet.
   * - ``ISR``
     - ``0x10``
     - Bits of the channels that rang us. Write 1 to acknowledge.
   * - ``IMR``
     - ``0x14``
     - Bits of the sources that are masked.
   * - ``IER``
     - ``0x18``
     - Write 1: unmask (enable) a source.
   * - ``IDR``
     - ``0x1C``
     - Write 1: mask (disable) a source.

Acknowledging is how the sender learns that a doorbell was received: writing
our ``ISR`` bit clears the sender's ``OBS`` bit. The Linux mailbox driver
waits for it.

A doorbell carries no data. The IPI block also has small message buffers;
they are not used.

The driver
~~~~~~~~~~

The channel, its registers and its GIC interrupt are chosen at compile time
from ``R5_CORE``; any other value is a compile error.

``ipi_init()``
   #. ``IDR = 0x0F0F0301``: mask every source. Only Linux will be unmasked.
   #. ``ISR = 0x0F0F0301``: drop doorbells left from before the firmware
      started, including one Linux may have sent while the core was stopped.
   #. Connects the channel's GIC interrupt to ``ipi_irq()``, at the default
      priority.
   #. ``IER = IPI_LINUX``: unmask Linux.
   #. Enables the GIC interrupt.

``ipi_irq()``, in interrupt context
   #. ``sources = ISR & ~IMR``.
   #. ``ISR = sources``: acknowledge at once, so Linux's send completes. A
      doorbell that arrives later sets ``ISR`` again and raises a new
      interrupt; nothing is lost between reading and acknowledging, because
      only the bits that were read are written back.
   #. If Linux rang, increments a counter, ``rung``, and executes ``sev`` to
      wake a background waiting in ``wfe`` (see :doc:`event_loop`).

``ipi_take()``
   Compares ``rung`` with the count it last returned. If they differ, it
   records the new count and returns ``true``. Several doorbells that arrive
   before the next call are thus **merged into one**: a doorbell carries no
   data, so the shared memory says what to do, however many times Linux rang.
   Only the interrupt handler writes ``rung`` and only ``ipi_take()`` writes
   its own copy, and a 32-bit read is atomic, so no doorbell can be lost
   between them.

``ipi_notify(dest)``
   Executes a ``dsb``, then writes ``dest`` to ``TRIG``. The ``dsb`` makes
   every earlier write, to the shared memory window in particular, complete
   before the doorbell leaves, so Linux never reads stale data after being
   rung. ``ipi_notify_linux()`` is ``ipi_notify(IPI_LINUX)``.

``ipi_busy(dest)``
   ``OBS & dest``: true while a doorbell to ``dest`` has not been
   acknowledged yet.

The Linux side
~~~~~~~~~~~~~~

``ucube_lkm`` uses the kernel's ZynqMP IPI mailbox driver, which reaches the
IPI registers through the secure firmware. Per core it requests two mailbox
channels, ``tx_<core>`` and ``rx_<core>``:

* to ring the core (``IOCTL_RING_RPU`` on ``/dev/uscope_shm_<core>``) it sends
  an empty message on ``tx_<core>``;
* when the core rings, the mailbox driver calls the module's receive callback,
  in interrupt context. The callback acknowledges the doorbell (an empty send
  on ``rx_<core>``: without it the next doorbell never arrives), lets the
  shared memory code answer it if it was a request for the window (see
  :doc:`shared_memory`), and otherwise counts it and wakes readers of
  ``/dev/uscope_shm_<core>``. ``read()`` returns the count as a ``uint32_t``
  and ``poll()`` reports it as readable.
