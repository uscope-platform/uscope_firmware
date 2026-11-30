uScope R5 firmware
==================

Bare-metal firmware for the two Cortex-R5F cores of the Zynq UltraScale+
real-time processing unit (RPU), running next to Linux on the application
processors (APU).

Linux loads one firmware image per core through remoteproc. Each core then
talks to the ``ucube_lkm`` kernel module (`uscope_module
<https://github.com/uscope-platform/uscope_module>`_) through two channels:

* **IPI messages**: 32-byte messages with a hardware interrupt, which give
  the core its shared memory window and signal requests;
* a **shared memory window** in DDR, allocated by the kernel module, where
  the application's requests and replies go.

R5_0 runs periodic tasks on a 1 ms tick; R5_1 reacts to interrupts from the
PL.

Features
--------

* **Runs from TCM**, code in ATCM, data and stacks in BTCM, or, built with
  ``R5_DDR=ON``, from the core's DDR carve-out with the interrupt paths kept
  in TCM.
* **Fenced in.** The MPU maps only what the firmware uses: its own TCM, the
  peripherals and its shared memory window. A bug on the R5 faults and is
  reported; it cannot corrupt Linux's memory or the secure firmware.
* **Builds anywhere.** Any ``arm-none-eabi`` GCC that ships newlib will do,
  the Vitis toolchain included, through CMake. Nothing has to be generated
  from the hardware design.
* **AMD's startup code.** The CPU, MPU, cache and exception setup comes from
  AMD's standalone BSP (MIT).
* **A small C++ event loop.** The application registers a handler per
  message type. No heap, exceptions or RTTI.
* **Periodic tasks and PL interrupts.** A 1 ms task scheduler with per-task
  timing on R5_0, and a PL interrupt straight to R5_1's FIQ, without the GIC
  or Linux.

Quick start
-----------

With an ``arm-none-eabi`` toolchain in ``PATH``:

.. code-block:: bash

   cmake --preset r5
   cmake --build --preset r5

This builds one image per core, ``build/uscope_firmware_r5_0.elf`` and
``build/uscope_firmware_r5_1.elf``. :doc:`usage/index` shows how to load and
use them; :doc:`internals/index` explains how they work.

.. toctree::
   :maxdepth: 2
   :caption: Contents

   usage/index
   internals/index
