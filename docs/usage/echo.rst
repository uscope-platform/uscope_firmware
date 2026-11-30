Example: shared memory echo
===========================

Linux sends the core an ``ipc_message`` of type ``ECHO_MSG`` carrying a
32-bit number; the core's handler for that type replaces the number with its
hex digits reversed, and the loop rings Linux back. ``0x12345678`` comes back
as ``0x87654321``.

It exercises every layer: IPI messages in both directions, the window
push, the non-cacheable mapping of the window on the R5, and the
event loop's dispatch on message type.

The firmware side
-----------------

``src/app/r5_0.cpp`` (or ``r5_1.cpp``, for the other core):

.. code-block:: cpp

   // R5 firmware entry point, called from xil-crt0.S once the CPU, MPU, caches
   // and C runtime are set up.

   #include <cstddef>
   #include <cstdint>

   #include "event_loop.hpp"

   namespace {

   constexpr std::uint32_t ECHO_MSG = 1;    // 0 is IPC_MSG_VERSION, answered by the loop

   std::uint32_t reverse_hex(std::uint32_t v)
   {
       std::uint32_t r = 0;

       for (int i = 0; i < 8; i++) {
           r = (r << 4) | (v & 0xFU);
           v >>= 4;
       }
       return r;
   }

   void echo(volatile ipc_message &msg, std::size_t, void *)
   {
       msg.message_data[0] = reverse_hex(msg.message_data[0]);
   }

   } // namespace

   int main()
   {
       uscope::EventLoop loop;

       loop.on_message(ECHO_MSG, echo);

       loop.run();
   }

That is the whole application. The points that matter:

* **One handler per type.** ``on_message`` puts ``echo`` in the loop's
  table for ``ECHO_MSG``. A request of any other type is answered by the
  loop with ``IPC_MSG_ERROR`` (see :doc:`../internals/event_loop`).
* **The reply goes over the request.** ``echo`` leaves ``message_type`` and
  ``message_size`` as they are and rewrites the one data word. A handler
  with a longer or shorter reply sets ``message_size``, up to the
  ``capacity`` it is given (unused here, so unnamed).
* **A robust handler checks the size.** ``echo`` trusts that the request
  carries at least one word; one that cannot trust its sender checks
  ``msg.message_size`` first. The loop has already checked that the size
  fits in the window.
* **``volatile``.** The window is memory Linux writes behind the compiler's
  back. Every access must really happen, in program order, so the reference is
  ``volatile``.
* **The answer is the doorbell.** When ``echo`` returns, the loop rings
  Linux. Its ``dsb`` makes sure the reply has reached memory before the
  doorbell does, so Linux never reads a stale answer.
* **The context pointer.** The last parameter, ``void *``, is the ``ctx``
  passed to ``on_message`` (``nullptr`` by default), for handlers that need
  state.
* **Time.** The handler runs in the main loop, not in the interrupt,
  with IRQs enabled. It may take as long as it needs; messages that arrive
  meanwhile are queued and served afterwards.

The Linux side
--------------

``tools/shm_echo.c`` in ``uscope_module`` drives the test from userspace
through ``/dev/uscope_shm_<core>``, the character device ``ucube_lkm`` creates
for each core:

.. code-block:: c

   struct ipc_message {           /* as in the firmware's src/core/ipc.h */
       uint32_t message_type;
       uint32_t message_size;
       uint32_t message_data[];
   };

   fd = open("/dev/uscope_shm_0", O_RDWR | O_SYNC);
   m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);

   in = strtoul(argv[1], NULL, 16);
   m->message_type = ECHO_MSG;
   m->message_size = 4;
   m->message_data[0] = in;
   __sync_synchronize();          /* the message must land before the doorbell */

   ioctl(fd, IOCTL_RING_RPU);     /* ring the core */

   pfd.fd = fd;
   pfd.events = POLLIN;
   poll(&pfd, 1, 1000);           /* wait for the core to ring back */
   read(fd, &n, sizeof(n));       /* doorbells received since the last read */
   __sync_synchronize();          /* read the answer only after the doorbell */

   if (m->message_type == IPC_MSG_ERROR)
       printf("refused: error %u for type %u\n", m->message_data[0], m->message_data[1]);
   else
       printf("0x%08x -> 0x%08x\n", in, m->message_data[0]);

* ``mmap`` maps the core's window; the kernel maps it uncached on the Linux
  side too (it is a ``dma_alloc_coherent`` buffer).
* ``ioctl(IOCTL_RING_RPU)`` (``4``) sends the core a doorbell message.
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

   ``version`` asks a core what it runs (type 0, answered by the event loop
   of any firmware): the application's version text, or the git commit it
   was built from, and whether the image runs from TCM or DDR:

   .. code-block:: console

      $ ./shm_echo version 0
      version: cbe60af0c1d2 (TCM)
      R5 log: version: cbe60af0c1d2 (TCM)

   ``raw TYPE SIZE`` sends any header, to see the error replies:

   .. code-block:: console

      $ ./shm_echo raw 7 0
      refused: error 1 (unknown type) for type 7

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

``refused: error 1 for type 1``
   The firmware has no handler for ``ECHO_MSG``: it is running the skeleton
   application, or another one.

The answer is the number unchanged
   The core answered without running the handler: it has no usable window.
   Check the log magic as above, and ``dmesg`` for ``ucube_lkm`` warnings: a
   missing ``ucube,rproc`` in the device tree means a core started after the
   module loaded never got its window.

``failed to set RPU Boot address`` when starting the core
   The ELF entry point is not 0. The linker script sets it to the vector
   table; see :ref:`entry-point`.
