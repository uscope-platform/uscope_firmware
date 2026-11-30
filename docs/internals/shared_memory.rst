Shared memory
=============

Each core exchanges data with Linux through one **window**: a block of DDR
that ``ucube_lkm`` allocates when it loads, and that both sides access
uncached. The kernel decides where the window is, so the firmware cannot know
its address at build time; it learns it at run time from an **IPI message**
(see :doc:`interrupts`).

The two kinds of traffic are kept apart:

* **Management** (Linux pushing the window, "there is a request in the
  window") travels in the IPI message buffers, 32 bytes per doorbell.
  It is small and the receiver knows what each doorbell is about without
  looking anywhere else.
* **The application's protocol** (requests, answers, bulk data) travels in
  the window, which is as large as the application needs.

The window
----------

Allocation (Linux)
~~~~~~~~~~~~~~~~~~

``ucube_shm_alloc()`` in ``ucube_lkm_shm.c`` allocates one window per core
with ``dma_alloc_coherent()``, from the kernel's contiguous memory pool (CMA),
after setting a 32-bit DMA mask.

* **Size**: the ``shm_size`` module parameter, default 1 MiB, the same for
  both cores. It must be a power of two between 16 KiB and 1 MiB.
  Any other value is rounded up to a power of two, clamped to that range, and
  reported with a warning. ``shm_size=0`` disables the windows.
* **Publication**: the physical address and size of each window appear in
  sysfs, as ``shm_addr_<core>`` and ``shm_size_<core>`` under
  ``/sys/bus/platform/drivers/ucube_lkm/<device>/``.
* **Userspace** maps a window with ``mmap()`` on ``/dev/uscope_shm_<core>``
  (``dma_mmap_coherent()``).

On ZynqMP the APU and the RPU are not cache coherent, so the kernel maps a
``dma_alloc_coherent()`` buffer **uncached** on the Linux side, in the kernel
and in userspace alike.

Why 1 MiB at most
~~~~~~~~~~~~~~~~~

The R5 maps the window with a single MPU region (below), and an MPU region
must be a power of two in size **and aligned to its size**.

``dma_alloc_coherent()`` aligns a buffer to its own size only up to
``CONFIG_CMA_ALIGNMENT`` pages: 2\ :sup:`8` pages, that is 1 MiB, with this
kernel's 4 KiB pages. A 2 MiB window is only 1 MiB-aligned. One was allocated
at ``0x4b500000`` during development: the firmware refused it, kept no
window, and answered every request without running the handler. Capping
``shm_size`` at 1 MiB keeps every window mappable.

Reach
~~~~~

The R5 is a 32-bit core and only reaches **DDR_LOW**, ``0x00000000`` to
``0x7FFFFFFF``; DDR_HIGH, at ``0x8_0000_0000``, is out of its address space,
and ``0x80000000`` upwards is the PL and peripherals. The kernel module's
32-bit DMA mask keeps allocations below 4 GiB, which on ZynqMP means in
DDR_LOW. In addition:

* the module does not announce a window that ends above 2 GiB (it warns
  instead);
* the firmware refuses a window below ``0x40000``: the core's own TCM
  occupies the bottom of its local address space and hides the DDR
  underneath.

Mapping (R5)
~~~~~~~~~~~~

``shm_init(base, size)`` in ``src/hal/shm.c``:

#. Checks that ``size`` is a power of two of at least 32 bytes, that
   ``base`` is aligned to it, and that the window lies within
   ``0x40000``–``0x80000000``. Otherwise it returns ``-1`` and changes
   nothing.
#. Picks an MPU region: the first free one (``Xil_GetNextMPURegion()``, so
   9 after ``Init_MPU()``'s nine, or 10 if the core has a DDR carve-out) the
   first time; afterwards the same one, disabled
   first (``Xil_DisableMPURegionByRegNum()``). Remapping never uses up
   regions.
#. Programs it with ``Xil_SetMPURegionByRegNum()``:

   .. code-block:: c

      NORM_SHARED_NCACHE | PRIV_RW_USER_RW | EXECUTE_NEVER

   Normal memory, not cacheable, shareable, readable and writable, never
   executed. DDR is otherwise not mapped (see :doc:`memory`): this region is
   what makes the window, and only the window, reachable.

Because both sides map the window uncached, plain loads and stores through
``volatile`` pointers see each other's data, with no cache maintenance.
Ordering is what remains:

* the R5's ``ipi_send()`` executes a ``dsb`` before ringing, so the answer
  is in memory before the doorbell arrives;
* the userspace side uses a full barrier (``__sync_synchronize()``) after
  writing a request and after receiving the doorbell.

``shm_base()``, ``shm_app_size()`` and ``shm_at(offset, len)`` (a
bounds-checked pointer into the application area) give access to it; the event
loop hands the application area to request handlers directly (see
:doc:`event_loop`).

Layout
~~~~~~

.. code-block:: text

   0                         size - 8 KiB                        size
   | application area        | log area                             |
   |   requests and answers  |   struct shm_log + ring buffer       |

* The **application area** belongs to the application's protocol: requests,
  answers, state. It is at least 8 KiB, since windows are at least 16 KiB
  (``SHM_MIN_SIZE``, matching the module's minimum ``shm_size``).
* The **log area**, the last 8 KiB, receives everything the firmware writes
  to stdout and stderr (see :doc:`runtime`).

Userspace maps the whole window, so nothing stops it from writing into the
log area; protocols must keep to the application area.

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
     - bytes written before any window existed, which had nowhere to go.
   * - ``+16``
     - ``data[]``
     - the ring: byte *n* of the output is at ``data[n % size]``.

``head`` wraps at ``size << 19`` (4 286 578 688), the largest multiple of the
ring size that a 32-bit counter can hold, so the position in the ring stays
continuous when it wraps.

The firmware (``shm_log_write()``, ``src/hal/shm_log.c``):

#. copies the bytes into ``data[]`` from ``head % size`` on, wrapping around;
   a write longer than the ring keeps only its last 8176 bytes;
#. executes a ``dmb``, so the bytes are in memory before the next step;
#. stores the new ``head``.

When a window is mapped, ``shm_log_attach()`` clears ``magic``, fills in the
header with ``head = 0``, then writes ``magic`` last. A new window (after a
module reload) therefore starts a new, empty log.

A reader keeps its own position, ``tail``. ``(head - tail) mod (size << 19)``
bytes are new; if that is more than ``size``, the oldest ones were overwritten
before it got to them (see :doc:`../usage/output`).

Pushing the window
------------------

The message
~~~~~~~~~~~

``ucube_lkm`` tells a core where its window is with an ``IPI_MSG_SHM_WINDOW``
message (``0x55490002``):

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

The kernel pushes it; the firmware never asks:

* **every time remoteproc starts the core**, from a remoteproc subdevice
  the module adds to the core (below);
* **when the module loads**, to a core that is already running, so it gets
  the new window.

The firmware side is ``struct ipi_msg`` and ``IPI_MSG_*`` in
``src/hal/ipi.h``; the module side is ``struct ucube_ipi_msg`` and
``RPU_IPI_*`` in ``ucube_lkm.h``. The two must agree.

Design choices
~~~~~~~~~~~~~~

*Why an IPI message.* Each doorbell then says what it is about, so
management never shows up on the request path: a request is an
``IPI_MSG_DOORBELL``, and the loop goes straight to the handler without
checking whether the window changed. An earlier design kept the window in a
mailbox at the end of BTCM and had the firmware compare it on every
doorbell; besides putting that check on every request, it made a module
reload run one request on the freed window.

*Why a remoteproc hook.* The module must learn that a core started without
the firmware telling it. remoteproc calls the ``start()`` of each of a core's
subdevices right after it releases the core (``rproc_start()``), every time:
first boot, ``echo start``, restart after a crash. The module finds each
core's remoteproc from ``ucube,rproc`` in the uScope node:

.. code-block:: text

   ucube,rproc = <&{/remoteproc@ffe00000/r5f@0}>,
                 <&{/remoteproc@ffe00000/r5f@1}>;

*Why the message survives the race.* The core is only just running when
``start()`` sends the window, so the firmware is nowhere near its IPI setup.
The message waits in the buffer with the doorbell pending. ``ipi_init()``
keeps Linux's pending doorbell (it only drops other sources'), and the
message is received as soon as the firmware enables IRQs.

*Why not at load to a stopped core.* The message would sit unacknowledged
and hold back the mailbox channel until the core boots, and the start hook
sends the window then anyway.

*Why 32 bits.* The ZynqMP's physical address space is 40 bits, but the R5
cannot address anything above 4 GiB, and the window must be in DDR_LOW anyway.
A wider address would only describe windows the R5 cannot use.

Firmware side
~~~~~~~~~~~~~

``EventLoop::map_window(addr, size)``
   Called for each ``IPI_MSG_SHM_WINDOW``:

   #. ``addr``/``size`` equal to the mapped window: nothing to do. The same
      window can come twice (at load while the core was booting, then from
      the start hook); remapping would reset the log.
   #. ``shm_init(addr, size)``. If it refuses the window, the previous one, if
      any, stays mapped and the refusal is printed to the log.
   #. Otherwise the ``on_window`` handler runs.

   No reply is sent: Linux does not wait for one.

Linux side
~~~~~~~~~~

``ucube_shm_build_window_msg()``
   At probe, for each window: builds the message once. The mailbox framework
   queues a pointer to the message, so it must outlive the send; the window
   does not move while the module is loaded, so the same message is sent
   every time. A window above 2 GiB gets no message, with a warning.

``ucube_rproc_attach()``
   After setting up a core's IPI channel: ``rproc_get_by_phandle()`` on the
   core's ``ucube,rproc`` entry, then ``rproc_add_subdev()`` under
   ``rproc->lock``, which serialises it with boot and shutdown. It also
   reads whether the core is running; if so, the window is sent now. Without
   the property, or if the remoteproc is not found (its driver not probed
   yet), it warns and the window is sent once at load, and never again.

``ucube_rproc_start()``
   The subdevice's ``start()``: sends the window. It never fails the boot.

``ucube_rproc_detach()``
   At unload, before the IPI channels are freed: removes the subdevice under
   ``rproc->lock`` and drops the remoteproc reference.

Sequences
---------

Core start (module already loaded)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. code-block:: text

   remoteproc              ucube_lkm                 R5 firmware
   ----------              ---------                 -----------
   load ELF
   start core  ----------------------------------->  boot (crt0, MPU, caches)
   start subdevices --->   ucube_rproc_start():
                           send SHM_WINDOW  ------>  (pending: IRQ not set up)
                                                     main(), EventLoop::run()
                                                     gic_init(), ipi_init()
                                                       keeps Linux's doorbell
                                                     irq_enable()
                                                     IRQ: copy message, ack
                                                     map_window():
                                                       shm_init(): MPU region
                                                     on_window handler
                                                     ... wait for messages

A request
~~~~~~~~~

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

Module load with the core running
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

On a reload the old window was freed and a new one allocated, often at the
same address.

.. code-block:: text

   ucube_lkm (new)                            R5 firmware (still running)
   ---------------                            ---------------------------
   allocate window W2
   attach to remoteproc: running
   send SHM_WINDOW(W2)  --------------------> map_window(W2):
                                                same as W1: nothing to do
                                                else: shm_init(W2), same
                                                MPU region, on_window handler

No request reaches the core in between: the device files only appear once
the module has probed.

Module unload with the core running
   The module frees the windows; the core keeps its mapping until the module
   is loaded again. Requests cannot arrive in between (the device files are
   gone), but nothing stops the application from touching the window on its
   own.

Core restarted while the module is loaded
   remoteproc runs the start hook again, and the new firmware gets the same
   window.

A window the firmware refuses
   It is reported in the log, if there is still a window to log to, and
   Linux is not told. Later requests run without a window: the loop replies
   without calling the request handler. With the 1 MiB cap this cannot happen
   with ``ucube_lkm``.

A request before any window
   The window is sent before userspace can ring, and messages from Linux are
   received in order, so this only happens if the window could not be sent.
   The loop replies without calling the handler, so Linux does not wait.
