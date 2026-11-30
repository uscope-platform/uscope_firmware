Build system
============

The firmware builds with CMake and any ``arm-none-eabi`` GCC that ships
newlib: the compilers that come with Vitis, the Arm GNU Toolchain or a
distribution's ``gcc-arm-none-eabi``.

Toolchain selection
-------------------

``cmake/toolchain-r5.cmake`` is the cross toolchain file. ``CMakeLists.txt``
sets it as the default ``CMAKE_TOOLCHAIN_FILE`` before ``project()``, so a
plain ``cmake -B build``, a preset and an IDE all cross compile.

The compiler is found with:

.. code-block:: cmake

   find_program(R5_GCC NAMES arm-none-eabi-gcc armr5-none-eabi-gcc NAMES_PER_DIR
                HINTS ${R5_TOOLCHAIN_PATH} REQUIRED)

* ``R5_TOOLCHAIN_PATH`` (a cache variable, or an environment variable of the
  same name) points at a toolchain's ``bin/`` directory. Left empty, ``PATH``
  is searched.
* ``NAMES_PER_DIR`` makes the directory win over the name: a compiler in
  ``R5_TOOLCHAIN_PATH`` is picked even if a differently named one comes first
  in ``PATH``.
* ``armr5-none-eabi-`` is the prefix of the compiler Vitis ships for the R5.
* ``g++``, ``objcopy`` and ``size`` are taken from the same directory, by
  replacing the ``gcc`` suffix.

Machine-specific paths belong in a ``CMakeUserPresets.json``, which is
git-ignored; the committed ``CMakePresets.json`` has no paths in it.

The configure stops unless the compiler's target triple matches
``^arm.*-eabi``, so a stale build directory or an IDE forcing the host
compiler is caught.

The default build type is ``MinSizeRel`` (``-Os -DNDEBUG``): code has 64 KiB
of ATCM. A function that needs speed can ask for it with
``__attribute__((optimize("O2")))``.

CPU flags
---------

.. code-block:: text

   C, C++:    -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard -mthumb
   assembly:  -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard -marm

* ``-mcpu=cortex-r5``: ARMv7-R, the Cortex-R5 pipeline.
* ``-mfpu=vfpv3-d16``: the R5F's floating point unit, VFPv3 with 16
  double-precision registers.
* ``-mfloat-abi=hard``: floating point arguments are passed in FPU registers.
* ``-mthumb`` for C and C++: Thumb-2, smaller than ARM code at nearly the
  same speed. A function can be built as ARM with
  ``__attribute__((target("arm")))``.
* ``-marm`` for assembly: the core takes exceptions in ARM state, so the
  vector table and the exception entry code are ARM.

The flags are in ``CMAKE_<LANG>_FLAGS_INIT``, so they reach CMake's own
compiler checks, the choice of library variant (below) and the link.

The C library
-------------

The C library is the newlib that comes with the compiler, from its own
sysroot. It is not downloaded or built.

GCC ships newlib in several variants ("multilibs") and picks one from the
compiler flags. At configure time CMake asks which:

.. code-block:: console

   $ arm-none-eabi-gcc -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard -mthumb \
         -print-multi-directory
   thumb/v7+fp/hard

and stops unless the answer contains ``hard``: a soft-float libc would not
match the hard-float calling convention.

The configure step prints what it found:

.. code-block:: text

   -- R5 compiler: .../arm-none-eabi-gcc (GCC 13.4.0)
   -- R5 C library: newlib 4.4.0, variant thumb/v7+fp/hard

A compiler without newlib stops the configure.

``R5_NEWLIB_NANO=ON`` (or the ``r5-nano`` preset) links newlib-nano instead,
with smaller ``printf`` and ``malloc``, through ``--specs=nano.specs``. Not
every toolchain has it: the configure checks for ``libc_nano.a`` in the chosen
variant and stops if it is missing. The Vitis toolchains do not have it.

System calls
~~~~~~~~~~~~

newlib needs a handful of system calls (``_write``, ``_read``, ``_sbrk``,
``_close``...) that a bare-metal program has to supply. ``src/runtime``
provides them (see :doc:`runtime`). ``--specs=nosys.specs`` links
``libnosys`` for the ones not provided yet (``_gettimeofday``, ``_times``):
its stubs fail, and the linker warns that they are "not implemented and will
always fail" if anything uses them.

Start files
~~~~~~~~~~~

A normal link adds the compiler's start files around the program:
``crt0.o`` (newlib's entry point, ``_start``), ``crti.o`` and ``crtbegin.o``
before it, ``crtend.o`` and ``crtn.o`` after it.

This firmware has its own entry point (``boot.S`` and ``xil-crt0.S``, see
:doc:`startup`), so it links with ``-nostartfiles``. It still needs
``crti.o``, ``crtbegin.o``, ``crtend.o`` and ``crtn.o`` (``_init``, ``_fini``
and the constructor tables), so CMake looks up their paths for the chosen
variant and adds them back around the objects:

.. code-block:: text

   "<CMAKE_CXX_COMPILER> <FLAGS> <CMAKE_CXX_LINK_FLAGS> <LINK_FLAGS>
    ${CRT_crti} ${CRT_crtbegin} <OBJECTS> -o <TARGET>
    <LINK_LIBRARIES> ${CRT_crtend} ${CRT_crtn}"

C++
---

The firmware's own code is C++23; the startup code (from the BSP), the GIC
and shared memory drivers and the runtime support are C. Three features that
need runtime support on bare metal are switched off for C++:

* ``-fno-exceptions``: no unwinding tables or exception runtime;
* ``-fno-rtti``: no type information, no ``dynamic_cast``/``typeid``;
* ``-fno-threadsafe-statics``: no locks around the initialisation of local
  statics (there is one thread).

Global constructors work: they are called by ``__libc_init_array`` before
``main()`` (see :doc:`startup`). The drivers' headers have ``extern "C"``
guards, so C and C++ can include them.

Targets
-------

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Target
     - What it is
   * - ``r5_startup``
     - An ``OBJECT`` library with ``src/init``: compiled once, linked into
       both images. It does not depend on the core.
   * - ``r5_printf``
     - An ``OBJECT`` library with the vendored ``printf``
       (``third_party/printf``), configured by ``src/runtime/printf_config.h``
       (:doc:`runtime`).
   * - ``r5_runtime``
     - An ``OBJECT`` library with ``src/runtime``, the C library and C++
       runtime support (:doc:`runtime`). Also shared by both images.
   * - ``uscope_firmware_r5_0``, ``uscope_firmware_r5_1``
     - One executable per core, made by ``add_r5_firmware(<core>)``. Each
       compiles ``src/app/r5_<core>.cpp``, ``src/core`` and ``src/hal`` with
       ``R5_CORE=<core>`` (the IPI channel and the GIC routing depend on it)
       and ``R5_DDR`` (0 or 1), and links with ``linker/r5_<core>.ld``, or
       ``linker/r5_<core>_ddr.ld`` with ``R5_DDR=ON``.
   * - ``git_version``
     - Writes ``git describe --always --dirty`` into
       ``build/generated/git_version.h`` at every build, for the version reply
       (:doc:`event_loop`). The file is rewritten only when the version
       changes.
   * - ``docs``
     - This documentation, when ``sphinx-build`` is installed.

Every executable is linked with:

* ``-T linker/r5_<core>.ld``, and ``-L linker`` so its ``INCLUDE
  r5_sections.ld`` is found;
* ``-Wl,--gc-sections``, which drops unused sections (the libraries are
  compiled with ``-ffunction-sections -fdata-sections``);
* ``-Wl,-Map=...``, a map file next to the ELF;
* ``-lm``;
* ``-Wl,--wrap=<name>`` for every allocation function, which makes
  allocating code fail to link (:doc:`runtime`);
* the linker scripts as ``LINK_DEPENDS``, so editing them relinks.

Presets
-------

``CMakePresets.json`` has three configure and build presets, all with Ninja
and ``MinSizeRel``:

* ``r5``: full newlib, everything in TCM, build directory ``build/``;
* ``r5-nano``: newlib-nano, build directory ``build-nano/``;
* ``r5-ddr``: code and data in the cores' DDR carve-outs (``R5_DDR=ON``, see
  :doc:`memory`), build directory ``build-ddr/``.

A post-build step prints each image's size.

CLion, VS Code (CMake Tools) and Qt Creator read the presets directly.
