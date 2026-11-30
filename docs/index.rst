uScope R5 firmware
==================

Bare-metal firmware for the two Cortex-R5F cores of the Zynq UltraScale+
real-time processing unit (RPU), running next to Linux on the application
processors (APU).

Linux loads one firmware image per core through remoteproc. Each core then
talks to the ``ucube_lkm`` kernel module (`uscope_module
<https://github.com/uscope-platform/uscope_module>`_) through two channels:

* **IPI messages**, a hardware interrupt in each direction carrying a
  32-byte message: the management channel, which pushes the core its window
  and says "look at the shared memory";
* a **shared memory window** in DDR, allocated by the kernel module at load
  time and pushed to the core whenever remoteproc starts it. The
  application's protocol lives here.

Features
--------

* **Runs entirely from TCM.** Code sits in the core's ATCM, data and stacks in
  its BTCM. Nothing is placed in DDR, so nothing competes with Linux for
  memory.
* **Fenced in.** The MPU maps only what the firmware uses: its own TCM, the
  peripherals and its shared memory window. A bug on the R5 faults and is
  reported; it cannot corrupt Linux's memory or the secure firmware.
* **Builds anywhere.** Any ``arm-none-eabi`` GCC that ships newlib will do,
  the Vitis toolchain included, through CMake, from the command line or any
  CMake-aware IDE. The configuration is a single hand-written header, so
  nothing has to be generated from the hardware design first.
* **Proven startup code.** The CPU, MPU, cache and exception setup comes from
  AMD's standalone BSP (MIT), stripped of everything that needs generated
  headers.
* **Dynamic shared memory.** The kernel allocates each core's window wherever
  it likes and pushes the address to the core in an IPI message every time
  remoteproc starts it, and again when the module is reloaded.
* **A small C++ event loop.** The application registers typed request
  handlers; the loop owns the interrupts and the IPI messages. No heap,
  exceptions or RTTI.

Quick start
-----------

With an ``arm-none-eabi`` toolchain in ``PATH``:

.. code-block:: bash

   cmake --preset r5
   cmake --build --preset r5

This builds one image per core, ``build/uscope_firmware_r5_0.elf`` and
``build/uscope_firmware_r5_1.elf``. :doc:`usage/index` shows how to load them
and run the shared memory echo example; :doc:`internals/index` explains how
every piece works.

.. toctree::
   :maxdepth: 2
   :caption: Contents

   usage/index
   internals/index
