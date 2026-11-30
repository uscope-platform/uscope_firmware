Architecture
============

The system
----------

The Zynq UltraScale+ processing system has two processor clusters:

* the **APU**, four Cortex-A53 cores running Linux;
* the **RPU**, two Cortex-R5F cores. This firmware runs the RPU in **split
  mode**: the two cores run independently, each with its own firmware image
  and its own 128 KiB of tightly coupled memory (TCM). Lockstep mode, where
  both cores run the same code as one, is not supported (see
  :doc:`limitations`).

Linux owns the system. It powers the R5 cores up and down, loads their
firmware and allocates the memory they share with it:

* **remoteproc** (the kernel's ``zynqmp_r5_remoteproc`` driver) loads an ELF
  image into a core's TCM and starts it, on request from userspace through
  ``/sys/class/remoteproc``. The cores appear as ``ffe00000.r5f`` (R5_0) and
  ``ffe90000.r5f`` (R5_1), named after their ATCM's global address.
* **ucube_lkm**, the uScope kernel module, allocates one shared memory window
  per core in DDR, exchanges IPI messages with the cores, pushes each core its
  window from a remoteproc start hook, and exposes the window and the
  doorbells to userspace as ``/dev/uscope_shm_<core>``.

The firmware does not use OpenAMP, rpmsg, libmetal or a remoteproc resource
table. The IPI messages (management) and the window (the application's data)
are all the communication there is, and the protocol in the window belongs to
the application.

.. graphviz::
   :caption: Who talks to whom. Dashed: memory accesses; solid: interrupts
             and control.

   digraph system {
       rankdir=TB;
       nodesep=0.4;
       ranksep=0.5;
       node [shape=box, fontname="sans-serif", fontsize=12];
       edge [fontname="sans-serif", fontsize=10];

       subgraph cluster_apu {
           label="APU (Linux)"; fontname="sans-serif"; fontsize=12;
           app [label="userspace\n(e.g. shm_echo)"];
           lkm [label="ucube_lkm"];
           rproc [label="remoteproc"];
           app -> lkm [label=" /dev/uscope_shm_<n>"];
       }

       ipi [label="IPI\nLinux: ch 7\nR5_0: ch 1, R5_1: ch 2", shape=ellipse];
       ddr [label="DDR: shared\nmemory window", shape=cylinder];

       subgraph cluster_rpu {
           label="RPU core n"; fontname="sans-serif"; fontsize=12;
           fw [label="firmware\n(EventLoop + application)"];
           tcm [label="TCM\nATCM: code\nBTCM: data, stacks, crash record"];
           fw -> tcm [style=dashed];
       }

       lkm -> ipi [dir=both, label=" messages:\n window, doorbells"];
       ipi -> fw [dir=both];
       app -> ddr [style=dashed, label=" mmap"];
       fw -> ddr [style=dashed];
       rproc -> tcm [label=" loads ELF,\n starts core"];
       rproc -> lkm [label=" start hook"];
   }

Source layout
-------------

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Path
     - Contents
   * - ``src/app/``
     - Each core's application and entry point: ``r5_0.cpp`` (periodic
       tasks) and ``r5_1.cpp`` (PL-driven foreground) (:doc:`scheduler`).
   * - ``src/core/``
     - ``uscope::EventLoop`` (C++): the background loop that owns the
       interrupt setup, the IPI messages and the shared memory window
       (:doc:`event_loop`); ``uscope::Scheduler``, the periodic tasks on
       R5_0's 1 ms tick (:doc:`scheduler`).
   * - ``src/hal/``
     - Drivers, written for this firmware: the RPU interrupt controller
       (``gic``), the core's IPI channel (``ipi``), the shared memory window
       (``shm``) and TTC3 (``ttc``) (:doc:`interrupts`, :doc:`shared_memory`).
   * - ``src/regs/``
     - Register maps, namespace ``uscope::regs``: one header per peripheral
       (``ttc.hpp``, ``gic.hpp``, ``ipi.hpp``) with its register blocks,
       bitfields, addresses, interrupt IDs and their compile-time checks,
       on the building blocks of ``reg.hpp``.
   * - ``src/runtime/``
     - C library and C++ runtime support: no allocation at run time
       (:doc:`runtime`).
   * - ``src/init/``
     - CPU startup, exception vectors, MPU and cache code, taken from AMD's
       standalone BSP (:doc:`startup`).
   * - ``Includes/``
     - Headers for ``src/init``, plus ``r5_config.h``, the hand-written
       replacement for the BSP's generated configuration.
   * - ``linker/``
     - The linker scripts: one memory map per core, one shared section
       layout (:doc:`memory`).
   * - ``third_party/``
     - Vendored code, unmodified, each with its license and provenance:
       ``printf`` (:doc:`runtime`).
   * - ``cmake/toolchain-r5.cmake``
     - The cross toolchain definition (:doc:`build`).
   * - ``docs/``
     - This documentation.

Layers
------

From the bottom up:

1. **Startup** (``src/init``, assembly and C): reset vector, stacks, FPU,
   MPU, caches, ``.bss``, C/C++ runtime initialisation, then ``main()``.
2. **Drivers** (``src/hal``, C++ behind C-style functions): plain functions
   over memory-mapped registers, whose maps live apart in ``src/regs``. They hold the little state they need in file-scope variables
   and never allocate.
3. **Event loop** (``src/core``, C++): one object that strings the drivers
   together into "wait for Linux, then do what it asked".
4. **Application** (``src/app/r5_<core>.cpp`` and whatever it includes):
   message handlers registered with the loop, and on R5_0 the periodic tasks.

Each core is built from the same common code plus its own application file.
Apart from that file, the differences between the two images come from the
``R5_CORE`` macro (0 or 1), which selects the core's IPI channel, its GIC
interrupt and the GIC routing, and R5_0's larger IRQ stack; the linker scripts of the two
cores have the same layout, because each core sees its own TCM at the same
local addresses.
