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
interrupts (PPIs) and 32 upwards shared peripheral interrupts (SPIs), where
every ZynqMP peripheral comes in.

One SGI is used: ``GIC_SGI_WAKE`` (0), which one core raises on the other
with ``gic_send_sgi(id, core)`` (a ``GICD_SGIR`` write) to wake its event
loop. Every event loop lets it in with ``gic_enable_sgi()`` at priority
``0xE0``, the lowest let through, and no handler: the dispatcher
acknowledges and ends it. SGI priority and enable bits are banked per core.

The driver is ``src/hal/gic.c``. Since the distributor is shared, each core
only touches the registers of the interrupts it connects, and routes those
to itself; the only global write is enabling the distributor.

``gic_init()``
~~~~~~~~~~~~~~

#. Reads the number of interrupt lines from ``GICD_TYPER``
   (``(ITLinesNumber + 1) * 32``), capped at the handler table's 256 entries.
#. ``GICD_CTLR = 1``: the distributor forwards interrupts.
#. ``GICC_PMR = 0xF0``: this core's priority mask lets through every
   priority numerically below ``0xF0``.
#. ``GICC_CTLR = 1``: this core's CPU interface signals interrupts.
#. Ends the interrupts a previous run left active: every SPI routed to this
   core with its ``GICD_ISACTIVER`` bit set gets a ``GICC_EOIR`` write,
   highest priority first. A panic inside an interrupt handler never ends
   its interrupt, and restarting the core does not reset the GIC: the
   CPU interface would keep running at that interrupt's priority and signal
   nothing at or below it again.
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
are level-sensitive. ``gic_set_edge(id)`` makes one edge-triggered, for a
source that only pulses its line (the watchdog). ``GICD_ICFGR`` packs 16
interrupts per word, so this is a read-modify-write of a word the other core
may share.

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

``gic_dispatch()`` serves every pending interrupt before returning.
Handlers run in IRQ mode, on the IRQ stack (1 KiB, 2 KiB on R5_0), with IRQs
masked: they are never nested, except for what a handler runs through
``irq_run_nested(fn, ctx)`` (``src/hal/irq_nested.S``):

#. saves ``SPSR_irq`` and its return address on the IRQ stack;
#. switches to System mode, aligns ``sp`` to 8 bytes and saves the
   interrupted code's ``sp`` and ``lr`` (System mode's own);
#. unmasks IRQs and calls ``fn(ctx)``;
#. masks IRQs, restores all of it and returns to the handler in IRQ mode.

While ``fn`` runs, the handler's interrupt is still active in the GIC, so
only interrupts of a strictly higher priority are signalled. A nested IRQ
overwrites ``LR_irq`` and ``SPSR_irq``; ``fn``, in System mode, does not use
them, and ``SPSR_irq`` was saved. The scheduler runs its tasks this way.

IPI messages
------------

The ZynqMP **inter-processor interrupt** (IPI) block lets each processor ring
others. Each channel has its own register block and GIC interrupt, and is a
bit in the others' registers.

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

The pairing must match the uScope node's mailboxes in the device tree:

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

Writing our ``ISR`` bit clears the sender's ``OBS`` bit: that is how the
sender learns a doorbell was received.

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
   * - ``IPI_MSG_CRASH`` ``0x55490003``
     - R5 to Linux
     - The core stopped in ``panic()``: ``data[]`` is its crash record
       (see :doc:`crashes`).
   * - ``IPI_MSG_PEER_STALLED`` ``0x55490004``
     - R5_0 to Linux
     - The other core stopped answering (see :doc:`watchdog`): ``data[0]``
       the core (1), ``data[1]`` how long its heartbeat has not moved in ms,
       ``data[2]`` its event loop count, ``data[3]`` its interrupt count.

The same definitions are in ``ucube_lkm.h`` (``struct ucube_ipi_msg``,
``RPU_IPI_*``).

The buffers are at ``0xFF990000``–``0xFF990FFF``: a 512-byte region per
channel, a 64-byte slot per destination, the request at ``+0x00`` and the
response at ``+0x20``, both written by the region's owner.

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

Responses are not used.

The driver
~~~~~~~~~~

``src/hal/ipi.cpp``; the channel and its GIC interrupt follow from
``R5_CORE``.

``ipi_init()``
   Accepts doorbells from Linux only. A message Linux sent before the
   firmware got here (the window, sent as remoteproc starts the core) is
   kept, and received once IRQs are enabled.

``ipi_receive(src, msg)``
   Takes the oldest queued message from ``src``, or returns ``false``. The
   interrupt handler copies each message into a 4-entry queue before
   acknowledging it; while the queue is full it leaves the doorbell
   unacknowledged, so Linux waits instead of overwriting a message.

``ipi_send(dest, msg)``
   Waits for the previous message to ``dest`` to be acknowledged (giving up
   after tens of milliseconds, with ``-1``), writes the message, executes a
   ``dsb`` and rings. The ``dsb`` makes earlier writes to the shared memory
   window visible before the doorbell. ``ipi_send_cmd(dest, cmd)`` sends a
   message with only a command.

``ipi_busy(dest)``
   True while a message to ``dest`` has not been acknowledged yet.

The Linux side
~~~~~~~~~~~~~~

``ucube_lkm`` uses the kernel's ZynqMP IPI mailbox driver, with two mailbox
channels per core, ``tx_<core>`` and ``rx_<core>``. On
``/dev/uscope_shm_<core>``:

* ``ioctl(IOCTL_RING_RPU)`` sends the core an ``IPI_MSG_DOORBELL``;
* ``poll()`` waits for the core's doorbell, and ``read()`` returns, as a
  ``uint32_t``, how many arrived since the last ``read()``.

The module sends the window with ``IPI_MSG_SHM_WINDOW`` (see
:doc:`shared_memory`). The mailbox nodes in the device tree must describe the
message buffers (``reg`` and ``reg-names``, as the generated ZynqMP device
tree does).
