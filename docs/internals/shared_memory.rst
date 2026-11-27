Shared memory
=============

Each core exchanges data with Linux through one **window**: a block of DDR
that ``ucube_lkm`` allocates when it loads, and that both sides access
uncached. The kernel decides where the window is, so the firmware cannot know
its address at build time; it learns it at run time from a **mailbox** in its
own TCM.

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

* the R5's ``ipi_notify()`` executes a ``dsb`` before ringing, so the answer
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

The mailbox
-----------

Layout
~~~~~~

The mailbox is the last 12 bytes of the core's BTCM, reserved by the linker
scripts (see :doc:`memory`):

.. list-table::
   :header-rows: 1
   :widths: 15 25 60

   * - Offset
     - Field
     - Written by
   * - ``+0``
     - ``magic``
     - The firmware: ``0x55534D42`` (``"USMB"``) means "this firmware has a
       mailbox".
   * - ``+4``
     - ``addr``
     - Linux, **last**: the window's physical address. ``0`` means "no window
       announced yet".
   * - ``+8``
     - ``size``
     - Linux, **before** ``addr``: the window's size in bytes.

.. list-table:: Where it is
   :header-rows: 1

   * - Core
     - R5 (local)
     - Linux (global)
   * - R5_0
     - ``0x2FFF4``
     - ``0xFFE2FFF4`` (BTCM ``0xFFE20000`` + ``0xFFF4``)
   * - R5_1
     - ``0x2FFF4``
     - ``0xFFEBFFF4`` (BTCM ``0xFFEB0000`` + ``0xFFF4``)

The firmware side is ``struct shm_mailbox`` and ``SHM_MAILBOX_MAGIC`` in
``src/hal/shm.h``; the module side is the ``RPU_SHM_MAILBOX_*`` and
``RPU<n>_BTCM_BASE`` constants in ``ucube_lkm.h``. The two must agree; the
linker script's assertion pins the firmware's half.

Design choices
~~~~~~~~~~~~~~

*Why in TCM.* TCM is the one memory both sides can find without being told
where it is: the firmware sees it at a fixed local address, Linux at a fixed
global one, and nothing has to be reserved in DDR.

*Why not in a loaded section.* The mailbox is outside ``.data`` and ``.bss``,
so the startup code never clears it. remoteproc does zero it when loading the
image (its segment has no file contents), but that happens before the core
starts, and the firmware initialises it explicitly anyway.

*Why a magic word.* The module must not write into a core that runs some
other firmware. The first test firmware, for one, kept its IRQ stack at the
top of BTCM, exactly where the mailbox is: an unconditional write would have
corrupted its stack. The module only writes when it reads the magic back.

*Why 32 bits.* The ZynqMP's physical address space is 40 bits, but the R5
cannot address anything above 4 GiB, and the window must be in DDR_LOW anyway.
A wider address would only describe windows the R5 cannot use.

*Why only in answer to a doorbell.* A core's TCM is powered only while
remoteproc has the core up; an APU access to powered-down TCM faults. The
module cannot tell from its side whether a core is running, but a core that
just rang certainly is. So the module reads or writes a core's mailbox only in
its receive callback, right after that core rang.

*Why size before address.* The firmware takes a non-zero ``addr`` that
differs from its current window to mean "a complete new announcement". The
module writes ``size`` first and ``addr`` second with ``writel()``, which
orders device writes, so whenever the firmware sees the new ``addr``, the new
``size`` is already there. The firmware reads ``addr`` first, then executes a
``dmb``, then reads ``size``.

Firmware side
~~~~~~~~~~~~~

``shm_mailbox_init()``
   ``addr = 0``, ``size = 0``, ``dmb``, ``magic = SHM_MAILBOX_MAGIC``,
   ``dmb``. The magic goes last: when Linux sees it, the rest is already
   cleared.

``shm_mailbox_check()``
   Called on every doorbell from Linux:

   #. ``addr == 0``: nothing announced; return 0.
   #. ``dmb``, read ``size``.
   #. ``addr``/``size`` equal to the mapped window: unchanged; return 0.
   #. ``addr``/``size`` equal to the last announcement it refused: return 0,
      so a bad window is reported once and does not turn every later doorbell
      into an error.
   #. ``shm_init(addr, size)``: return 1 if mapped, -1 (and remember the
      pair) if refused.

   A return of 1 or -1 means the doorbell was an announcement, not a request;
   the event loop acts on that (see :doc:`event_loop`).

Linux side
~~~~~~~~~~

``ucube_shm_map_mailbox()``
   At probe, for each core with a window and a doorbell: ``devm_ioremap()``
   of the 12 bytes at the core's BTCM base + ``0xFFF4``. It only maps them; it
   reads and writes nothing, since the core may be off. A window above 2 GiB
   is not mapped, with a warning.

``ucube_shm_announce()``
   Called from the IPI receive callback, in interrupt context, every time the
   core rings:

   #. No mailbox mapped, or ``magic`` not ``0x55534D42``: return false (an
      ordinary doorbell, or a firmware without a mailbox).
   #. ``addr`` and ``size`` already hold this window: return false.
   #. ``writel(size)``, ``writel(addr)``, ring the core, return true.

   When it returns true, the doorbell was the firmware asking for its window;
   the callback does not count it or wake userspace.

``ucube_ipi_init_core()``
   After setting up a core's doorbell, maps its mailbox and, if that worked,
   rings the core once. See "module reload" below.

``ucube_shm_free_windows()``
   Clears the mailbox pointer before freeing a window; the mapping itself is
   released with the device.

Sequences
---------

Core start (module already loaded)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

.. code-block:: text

   remoteproc            R5 firmware                         ucube_lkm
   ----------            -----------                         ---------
   load ELF into TCM
   (mailbox zeroed)
   start core  ------->  boot, main(), EventLoop::run()
                         shm_mailbox_init()
                           addr = size = 0, magic = USMB
                         gic_init(), ipi_init(), irq_enable()
                         ring Linux ("hello")  ------------> rx callback
                                                             ack the doorbell
                                                             announce():
                                                               magic ok, addr 0 != window
                                                               writel(size), writel(addr)
                                                  <--------    ring core
                                                             (not passed to userspace)
                         doorbell
                         shm_mailbox_check() -> 1
                           shm_init(addr, size): MPU region 9
                         on_window handler
                         (no reply)
                         ... wait for requests

A request
~~~~~~~~~

.. code-block:: text

   userspace             ucube_lkm                 R5 firmware
   ---------             ---------                 -----------
   write request into
   the window, barrier
   ioctl(RING_RPU) ----> ring core  -------------> doorbell
                                                   shm_mailbox_check() -> 0
                                                   request handler(window)
                                                   dsb, ring Linux
                         rx callback   <----------
                         ack, announce() -> false
                         count, wake readers
   poll() returns
   read(): count
   barrier, read answer

Module reload with the core running
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

The old window is freed and a new one allocated, often at the same address.
The core still has the old one mapped.

.. code-block:: text

   ucube_lkm (new)                            R5 firmware (still running)
   ---------------                            ---------------------------
   allocate window W2
   map mailbox, ring core  -----------------> doorbell
                                              shm_mailbox_check(): mailbox still
                                              holds W1 = the mapped window -> 0
                                              request handler(W1)   <-- see below
                                              ring Linux
   rx callback   <----------------------------
   announce(): magic ok, mailbox W1 != W2
     writel(size), writel(addr = W2)
     ring core  ----------------------------> doorbell
                                              shm_mailbox_check() -> 1
                                              shm_init(W2): same MPU region
                                              on_window handler

The check-in doorbell arrives before the mailbox is updated, so the firmware
takes it for a request and runs the request handler **on the old window**,
which the kernel has already freed. If the new window landed at the same
address the handler merely sees stale data; if not, its writes land in memory
the kernel may have given to someone else. This is a known limitation (see
:doc:`limitations`).

If the new window has the same address and size as the old one, the
announcement finds nothing to update, returns false, and the core's reply is
counted as an ordinary doorbell: userspace sees one extra doorbell after the
reload.

Core not running at module load
   The check-in doorbell stays pending in the core's IPI channel. When the
   core starts, ``ipi_init()`` discards it, and the normal start sequence
   follows.

Module unload with the core running
   The module frees the windows; the core keeps its mapping and the mailbox
   keeps the old address until the module is loaded again. Requests cannot
   arrive in between (the device files are gone), but nothing stops the
   application from touching the window on its own.

A window the firmware refuses
   ``shm_mailbox_check()`` returns -1 once; the loop neither calls a handler
   nor replies. Later requests run without a window: the loop replies without
   calling the request handler. Linux is not told. With the 1 MiB cap this
   cannot happen with ``ucube_lkm``.

A request before any window
   Linux rings before it ever announced a window (only possible if
   userspace rings while the core's hello is still being answered). The loop
   replies without calling the handler, so Linux does not wait.
