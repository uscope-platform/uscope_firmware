Example: shared memory echo
===========================

Linux writes a 32-bit number into the shared memory window and rings the
core; the core writes the number back with its hex digits reversed and rings
Linux. ``0x12345678`` comes back as ``0x87654321``.

It exercises every layer: IPI messages in both directions, the window
push, the non-cacheable mapping of the window on the R5, and the
event loop's request dispatch.

The firmware side
-----------------

``src/main.cpp``:

.. code-block:: cpp

   // R5 firmware entry point, called from xil-crt0.S once the CPU, MPU, caches
   // and C runtime are set up.

   #include <cstdint>

   #include "event_loop.hpp"

   namespace {

   // The request: what Linux leaves at the start of the window
   struct Echo {
       std::uint32_t in;
       std::uint32_t out;
   };

   std::uint32_t reverse_hex(std::uint32_t v)
   {
       std::uint32_t r = 0;

       for (int i = 0; i < 8; i++) {
           r = (r << 4) | (v & 0xFU);
           v >>= 4;
       }
       return r;
   }

   void echo_request(volatile Echo &e, void *)
   {
       e.out = reverse_hex(e.in);
   }

   } // namespace

   int main()
   {
       uscope::EventLoop loop;

       loop.on_request(echo_request);

       loop.run();
   }

That is the whole application. The points that matter:

* **The request type is the window.** ``on_request`` deduces ``Echo`` from the
  handler's signature and hands over the start of the shared memory window as
  a ``volatile Echo &``. There is no pointer, cast or size check in the
  handler: the loop only calls it once a window is mapped, and a
  ``static_assert`` rejects, at compile time, a request type that would not fit
  in the smallest application area: 8 KiB, since windows are at least
  16 KiB and the firmware keeps its log in the last 8.
* **``volatile``.** The window is memory Linux writes behind the compiler's
  back. Every access must really happen, in program order, so the reference is
  ``volatile``.
* **The answer is the doorbell.** When ``echo_request`` returns, the loop rings
  Linux. Its ``dsb`` makes sure the write to ``out`` has reached memory before
  the doorbell does, so Linux never reads a stale answer.
* **The context pointer.** The second parameter, ``void *``, is the ``ctx``
  passed to ``on_request`` (``nullptr`` by default), for handlers that need
  state. ``echo_request`` has none, so it leaves it unnamed.
* **Time.** The handler runs in the main loop, not in the interrupt,
  with IRQs enabled. It may take as long as it needs; doorbells that arrive
  meanwhile are recorded and served afterwards.

The Linux side
--------------

``tools/shm_echo.c`` in ``uscope_module`` drives the test from userspace
through ``/dev/uscope_shm_<core>``, the character device ``ucube_lkm`` creates
for each core:

.. code-block:: c

   struct echo {                  /* must match Echo in the firmware */
       uint32_t in;
       uint32_t out;
   };

   fd = open("/dev/uscope_shm_0", O_RDWR | O_SYNC);
   e = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

   e->in = strtoul(argv[1], NULL, 16);
   __sync_synchronize();          /* the number must land before the doorbell */

   ioctl(fd, IOCTL_RING_RPU);     /* ring the core */

   pfd.fd = fd;
   pfd.events = POLLIN;
   poll(&pfd, 1, 1000);           /* wait for the core to ring back */
   read(fd, &n, sizeof(n));       /* doorbells received since the last read */
   __sync_synchronize();          /* read the answer only after the doorbell */

   printf("0x%08x -> 0x%08x\n", e->in, e->out);

* ``mmap`` maps the core's window; the kernel maps it uncached on the Linux
  side too (it is a ``dma_alloc_coherent`` buffer).
* ``ioctl(IOCTL_RING_RPU)`` (``4``) rings the core's IPI channel.
* ``poll`` returns when the core rings back; ``read`` returns, as a
  ``uint32_t``, how many doorbells arrived since the last ``read``.

Build it on the board with ``gcc -O2 -Wall -o shm_echo shm_echo.c``.

Running it
----------

1. **Build the firmware** on the development machine:

   .. code-block:: bash

      cmake --preset r5
      cmake --build --preset r5

2. **Install it** on the board, one image per core, under ``/lib/firmware``.
   The name is free; here it is ``uscope/rpu_<core>.elf``:

   .. code-block:: bash

      sudo mkdir -p /lib/firmware/uscope
      sudo cp uscope_firmware_r5_0.elf /lib/firmware/uscope/rpu_0.elf
      sudo cp uscope_firmware_r5_1.elf /lib/firmware/uscope/rpu_1.elf

3. **Load the kernel module** (if it is not loaded at boot):

   .. code-block:: bash

      sudo insmod ucube_lkm.ko

4. **Start the cores** through remoteproc. ``remoteproc0`` is R5_0
   (``ffe00000.r5f``) and ``remoteproc1`` is R5_1 (``ffe90000.r5f``); check
   ``/sys/class/remoteproc/remoteproc*/name`` if in doubt:

   .. code-block:: bash

      echo uscope/rpu_0.elf | sudo tee /sys/class/remoteproc/remoteproc0/firmware
      echo start            | sudo tee /sys/class/remoteproc/remoteproc0/state
      echo uscope/rpu_1.elf | sudo tee /sys/class/remoteproc/remoteproc1/firmware
      echo start            | sudo tee /sys/class/remoteproc/remoteproc1/state

   ``dmesg`` shows each core coming up. The ``no resource table found`` line is
   expected: the firmware does not use one.

   .. code-block:: text

      remoteproc remoteproc0: powering up ffe00000.r5f
      remoteproc remoteproc0: Booting fw image uscope/rpu_0.elf, size 21536
      remoteproc remoteproc0: no resource table found.
      remoteproc remoteproc0: remote processor ffe00000.r5f is now up

5. **Run the test** on each core:

   .. code-block:: console

      $ ./shm_echo 0xCAFEBEEF 0
      0xcafebeef -> 0xfeebefac
      $ ./shm_echo 0xDEADBEBE 1
      0xdeadbebe -> 0xebebdaed

Checking the window
-------------------

``ucube_lkm`` pushes each core its window in an IPI message whenever
remoteproc starts the core (see :doc:`../internals/shared_memory`). Once the
firmware has mapped it, it writes the log header at the start of the
window's last 8 KiB, so the magic there shows the firmware got the right
window:

.. code-block:: console

   $ cat /sys/bus/platform/drivers/ucube_lkm/*/shm_addr_0
   0x4b300000
   $ cat /sys/bus/platform/drivers/ucube_lkm/*/shm_size_0
   1048576
   $ sudo devmem2 0x4b3fe000 w       # 0x4b300000 + 1 MiB - 8 KiB
   0x4b3fe000: 0x474f4c55            # "ULOG": the firmware mapped this window

The last message Linux sent the core is still in its IPI buffer,
``0xFF990600`` for R5_0 and ``0xFF990640`` for R5_1: ``0x55490002`` followed
by the address and size if it was the window, ``0x55490001`` if it was a
request.

When it goes wrong
------------------

``no doorbell from the R5 within 1 s``
   The core is not running, is running other firmware, or crashed. Check
   ``/sys/class/remoteproc/remoteproc<n>/state``, and the crash record (see
   :doc:`../internals/crashes`).

The answer is ``0x00000000`` or an old value
   The core answered without running the handler: it has no usable window.
   Check the log magic as above, and ``dmesg`` for ``ucube_lkm`` warnings: a
   missing ``ucube,rproc`` in the device tree means a core started after the
   module loaded never got its window.

``failed to set RPU Boot address`` when starting the core
   The ELF entry point is not 0. The linker script sets it to the vector
   table; see :ref:`entry-point`.
