Interrupts and IPI messages
===========================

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

Handlers run in IRQ mode, on the IRQ stack (1 KiB, 8 KiB on R5_0 for the
scheduler's tasks), with IRQs masked: they are
never nested. They should be short; the event loop keeps its interrupt work to
queueing IPI messages.

IPI messages
------------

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

Per channel (``regs::ipi::Block`` in ``src/regs/ipi.hpp``):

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
waits for it before it sends the next message.

Message buffers
~~~~~~~~~~~~~~~

Every doorbell carries a 32-byte message, ``struct ipi_msg``: a ``cmd`` word
and 7 data words. The messages are the **management channel**; the
application's data goes through the shared memory window.

.. list-table::
   :header-rows: 1
   :widths: 30 15 55

   * - ``cmd``
     - Direction
     - Meaning
   * - ``IPI_MSG_DOORBELL`` ``0x55490001``
     - both
     - The application's protocol has something in the window. No data.
   * - ``IPI_MSG_SHM_WINDOW`` ``0x55490002``
     - Linux to R5
     - The core's window: ``data[0]`` address, ``data[1]`` size (see
       :doc:`shared_memory`).

The "UI" prefix makes a zeroed or stale buffer easy to tell from a message.
The same definitions are in ``ucube_lkm.h`` (``struct ucube_ipi_msg``,
``RPU_IPI_*``).

The buffers are in a separate block, ``0xFF990000``–``0xFF990FFF``: a
512-byte region per buffered channel, a 64-byte slot per destination, with
the request at ``+0x00`` and the response at ``+0x20``, both written by the
region's owner. Slot indices: RPU0 0, RPU1 1, APU 2, channel 7 3.

.. list-table:: Buffers used with Linux
   :header-rows: 1

   * - Core
     - Linux to core (read by the R5)
     - Core to Linux (written by the R5)
   * - R5_0
     - ``0xFF990600``
     - ``0xFF9900C0``
   * - R5_1
     - ``0xFF990640``
     - ``0xFF9902C0``

They are the ``local_request_region`` and ``remote_request_region`` of
``ipi_7_to_ipi_1`` and ``ipi_7_to_ipi_2`` in the generated device tree, which
the kernel's mailbox driver maps. Responses are not used. The block is inside
the MPU's ``0xFF000000`` Device region (see :doc:`memory`).

The driver
~~~~~~~~~~

The channel, its registers and its GIC interrupt are chosen at compile time
from ``R5_CORE``; any other value is a compile error.

``ipi_init()``
   #. ``IDR = 0x0F0F0301``: mask every source. Only Linux will be unmasked.
   #. ``ISR = 0x0F0F0301 & ~IPI_LINUX``: drop doorbells others left pending,
      but **keep Linux's**: ``ucube_lkm`` sends the window as remoteproc
      starts the core, possibly before the firmware gets here, and that
      message is still waiting in its buffer.
   #. Connects the channel's GIC interrupt to ``ipi_irq()``, at the default
      priority.
   #. ``IER = IPI_LINUX``: unmask Linux.
   #. Enables the GIC interrupt. A pending message fires as soon as IRQs
      are enabled.

``ipi_irq()``, in interrupt context
   For each peer (only Linux for now) whose bit is set in ``ISR & ~IMR``:

   #. If its queue (4 messages) is full: mask the source with ``IDR`` and
      leave the doorbell **unacknowledged**. Linux then waits instead of
      overwriting a message nobody has read.
   #. Otherwise copy the 32 bytes out of the buffer, **then** acknowledge
      (``ISR`` bit): once acknowledged, Linux may write its next message.
      Both are Device accesses, so they happen in program order.
   #. ``dmb``, advance the queue's ``head``.

   Then ``sev``, to wake a background waiting in ``wfe`` (see
   :doc:`event_loop`).

``ipi_receive(src, msg)``
   Takes the oldest queued message from ``src``, or returns ``false``. Then
   writes the source's bit to ``IER``: if the queue was full, this unmasks it
   and a doorbell left pending fires again at once. The queue has one
   producer (the interrupt) and one consumer (the background), each writing
   only its own index, so it needs no lock.

``ipi_send(dest, msg)``
   Waits for ``OBS & dest`` to clear: the destination's buffer still holds
   our previous message until it acknowledges. It gives up after a million
   polls (tens of milliseconds), returning ``-1`` without sending, so a
   firmware whose Linux side is not listening does not hang. Then it writes
   the 32 bytes into the buffer, executes a ``dsb`` and writes ``dest`` to
   ``TRIG``. The ``dsb`` makes every earlier write, to the shared memory
   window in particular, complete before the doorbell leaves, so Linux never
   reads stale data. ``ipi_send_cmd(dest, cmd)`` sends a message with only a
   command.

``ipi_busy(dest)``
   ``OBS & dest``: true while a message to ``dest`` has not been
   acknowledged yet.

The peers are a table in ``ipi.cpp``: a mask bit and the buffer slot index
each. Another sender, such as the other R5 core, is one more entry.

The Linux side
~~~~~~~~~~~~~~

``ucube_lkm`` uses the kernel's ZynqMP IPI mailbox driver, which reaches the
IPI registers through the secure firmware. Per core it requests two mailbox
channels, ``tx_<core>`` and ``rx_<core>``:

* to ring the core (``IOCTL_RING_RPU`` on ``/dev/uscope_shm_<core>``) it
  sends an ``IPI_MSG_DOORBELL`` message on ``tx_<core>``. Every send carries
  a message: an empty one would leave the previous message in the buffer, and
  the core would act on it again. The mailbox framework queues a pointer to
  the message, so the module builds its messages once and keeps them;
* when the core sends, the mailbox driver copies the buffer and calls the
  module's receive callback, in interrupt context. The callback acknowledges
  (an empty send on ``rx_<core>``: without it the next message never
  arrives), then counts an ``IPI_MSG_DOORBELL`` and wakes readers of
  ``/dev/uscope_shm_<core>``. ``read()`` returns the count as a ``uint32_t``
  and ``poll()`` reports it as readable. Unknown commands are logged.
* the window is pushed with ``IPI_MSG_SHM_WINDOW`` from a remoteproc start
  hook (see :doc:`shared_memory`).

The mailbox nodes must describe the message buffers (``reg`` and
``reg-names``, as the generated ZynqMP device tree does); without them the
driver works doorbell-only and the module logs that messages have no buffer.
