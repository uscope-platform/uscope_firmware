Shared memory
=============

Each core exchanges data with Linux through one **window**: a block of DDR
that ``ucube_lkm`` allocates when it loads, and that both sides access
uncached. Its address is only known at run time: ``ucube_lkm`` sends it to
the core in an IPI message (see :doc:`interrupts`).

* **Management** (the window's address, "there is a request in the
  window") travels in the 32-byte IPI messages.
* **The application's protocol** (requests, answers, data) travels in the
  window.

The window
----------

Allocation (Linux)
~~~~~~~~~~~~~~~~~~

``ucube_lkm`` allocates one window per core with ``dma_alloc_coherent()``,
below 4 GiB.

* **Size**: the ``shm_size`` module parameter, default 1 MiB, the same for
  both cores: a power of two from 16 KiB to 1 MiB. Other values are rounded
  up and clamped to that range, with a warning. ``shm_size=0`` disables the
  windows.
* **Address and size**: in sysfs, ``shm_addr_<core>`` and ``shm_size_<core>``
  under ``/sys/bus/platform/drivers/ucube_lkm/<device>/``.
* **Userspace** maps a window with ``mmap()`` on ``/dev/uscope_shm_<core>``.

The R5 maps the window with one MPU region, which must be a power of two in
size and aligned to its size. ``dma_alloc_coherent()`` only guarantees that
alignment up to 1 MiB, hence the cap.

The R5 only reaches DDR_LOW (below 2 GiB), and its TCM hides the DDR below
``0x40000``: the module does not announce a window above 2 GiB, and the
firmware refuses one below ``0x40000``.

Mapping (R5)
~~~~~~~~~~~~

``shm_init(base, size)`` in ``src/hal/shm.c`` checks the window (power of
two, aligned, within ``0x40000``–``0x80000000``) and maps it with one MPU
region, normal memory, not cacheable, execute-never. Remapping reuses the
same region. DDR is otherwise not mapped (see :doc:`memory`).

Both sides map the window uncached, so plain loads and stores through
``volatile`` pointers see each other's data, with no cache maintenance.
Ordering is what remains:

* the R5's ``ipi_send()`` executes a ``dsb`` before ringing, so the answer
  is in memory before the doorbell arrives;
* the Linux side uses a full barrier (``__sync_synchronize()``) after
  writing a request and after receiving the doorbell.

Layout
~~~~~~

.. code-block:: text

   0                         size - 8 KiB                        size
   | application area        | log area                             |
   |   requests and answers  |   struct shm_log + ring buffer       |

* The **application area** belongs to the application's protocol. It is at
  least 8 KiB (windows are at least 16 KiB). The event loop hands the
  request, an ``ipc_message`` at its start, to the handler for its type
  (see :doc:`event_loop`).
* The **log area**, the last 8 KiB, receives everything the firmware writes
  to stdout and stderr (see :doc:`runtime`). Protocols must not write into
  it.

The log area
~~~~~~~~~~~~

A ring buffer with one writer, the firmware, and any number of readers on the
Linux side. A 16-byte header, then 8176 bytes of data:

.. list-table::
   :header-rows: 1
   :widths: 12 15 73

   * - Offset
     - Field
     - Meaning
   * - ``+0``
     - ``magic``
     - ``0x474F4C55`` (``"ULOG"``) once the header is valid.
   * - ``+4``
     - ``size``
     - bytes of data: 8176.
   * - ``+8``
     - ``head``
     - bytes ever written, modulo ``size << 19``.
   * - ``+12``
     - ``lost``
     - bytes written before any window existed that did not fit in the
       firmware's 1 KiB early buffer. The first 1 KiB is kept, and starts the
       log.
   * - ``+16``
     - ``data[]``
     - the ring: byte *n* of the output is at ``data[n % size]``.

``head`` wraps at ``size << 19``, a multiple of the ring size, so the
position in the ring stays continuous when it wraps. The firmware copies the
bytes into ``data[]``, executes a ``dmb``, then stores the new ``head``. A
newly mapped window starts an empty log.

A reader keeps its own position, ``tail``: ``(head - tail) mod (size << 19)``
bytes are new; more than ``size`` means the oldest were overwritten before
it read them (see :doc:`../usage/output`).

Sending the window to the core
------------------------------

``ucube_lkm`` sends a core its window with an ``IPI_MSG_SHM_WINDOW`` message
(``0x55490002``):

.. list-table::
   :header-rows: 1
   :widths: 15 25 60

   * - Offset
     - Field
     - Content
   * - ``+0``
     - ``cmd``
     - ``0x55490002``
   * - ``+4``
     - ``data[0]``
     - the window's physical address
   * - ``+8``
     - ``data[1]``
     - the window's size in bytes

It sends it every time remoteproc starts the core, and when the module loads
to a core that is already running. The firmware never asks. For that the
module needs each core's remoteproc node in the uScope device tree node:

.. code-block:: text

   ucube,rproc = <&{/remoteproc@ffe00000/r5f@0}>,
                 <&{/remoteproc@ffe00000/r5f@1}>;

Without it, the module warns and sends the window only at load: a core
started later gets none until the module is reloaded.

The message is sent as the core starts, before its firmware has set up IPI;
it waits in the IPI buffer, and the firmware receives it once it enables
IRQs. The firmware ignores a window identical to the one it has mapped, and
does not reply.

The firmware side is ``struct ipi_msg`` and ``IPI_MSG_*`` in
``src/hal/ipi.h``; the module side is ``struct ucube_ipi_msg`` and
``RPU_IPI_*`` in ``ucube_lkm.h``. The two must agree.

A request
---------

.. code-block:: text

   userspace             ucube_lkm                 R5 firmware
   ---------             ---------                 -----------
   write request into
   the window, barrier
   ioctl(RING_RPU) ----> send DOORBELL ----------> IRQ: copy message, ack
                                                   request handler(window)
                                                   dsb, send DOORBELL
                         rx callback   <----------
                         ack, count,
                         wake readers
   poll() returns
   read(): count
   barrier, read answer

Module reload and core restart
------------------------------

* **Module reloaded with the core running:** the module allocates a new
  window, often at the same address, and sends it at load. No request
  reaches the core in between: the device files only exist once the module
  has probed.
* **Module unloaded:** the core keeps its mapping of the freed window until
  the module is loaded again. The application must not use the window on its
  own in between.
* **Core restarted:** it gets the same window when remoteproc starts it.
