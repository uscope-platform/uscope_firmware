Build system
============

The firmware builds with CMake and any ``arm-none-eabi`` GCC that ships
newlib: the compilers that come with Vitis, the Arm GNU Toolchain or a
distribution's ``gcc-arm-none-eabi``.

Toolchain selection
-------------------

``cmake/toolchain-r5.cmake`` is the cross toolchain file. ``CMakeLists.txt``
sets it as the default ``CMAKE_TOOLCHAIN_FILE`` *before* ``project()``, so a
plain ``cmake -B build``, a preset and an IDE all cross compile. Without that
default, a configure without the preset would silently pick the host's
compiler.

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
* ``R5_TOOLCHAIN_PATH`` is added to ``CMAKE_TRY_COMPILE_PLATFORM_VARIABLES``,
  because CMake re-runs the toolchain file in a fresh project for its compiler
  checks.

Machine-specific paths belong in a ``CMakeUserPresets.json``, which is
git-ignored; the committed ``CMakePresets.json`` has no paths in it.

After ``project()``, ``CMakeLists.txt`` runs ``${CMAKE_C_COMPILER}
-dumpmachine`` and stops unless the target triple matches ``^arm.*-eabi``.
That catches a build directory that was configured with the host compiler
earlier, which CMake would otherwise keep using from its cache, and an IDE
that forces its own compiler.

The default build type is ``Release`` (``-O3 -DNDEBUG``), so a plain configure
builds the same image as the presets.

CPU flags
---------

.. code-block:: text

   -mcpu=cortex-r5 -marm -mfpu=vfpv3-d16 -mfloat-abi=hard

* ``-mcpu=cortex-r5``: ARMv7-R, the Cortex-R5 pipeline.
* ``-marm``: ARM (32-bit) instructions rather than Thumb-2. The startup code
  is written in ARM state.
* ``-mfpu=vfpv3-d16``: the R5F's floating point unit, VFPv3 with 16
  double-precision registers.
* ``-mfloat-abi=hard``: floating point arguments are passed in FPU registers.

The flags are in ``CMAKE_<LANG>_FLAGS_INIT`` for C, C++ and assembly, so they
reach CMake's own compiler checks, the choice of library variant (below) and
the link.

The C library
-------------

The C library is the newlib that comes with the compiler, from its own
sysroot. It is not downloaded or built.

GCC ships newlib in several variants ("multilibs") and picks one from the
compiler flags. At configure time CMake asks which:

.. code-block:: console

   $ arm-none-eabi-gcc -mcpu=cortex-r5 -marm -mfpu=vfpv3-d16 -mfloat-abi=hard \
         -print-multi-directory
   thumb/v7+fp/hard

and stops unless the answer contains ``hard``: a soft-float libc would not
match the hard-float calling convention. The variant is a Thumb-2 build of
newlib; ARM and Thumb code call each other freely on the R5.

The configure step prints what it found:

.. code-block:: text

   -- R5 compiler: .../arm-none-eabi-gcc (GCC 13.4.0)
   -- R5 C library: newlib 4.4.0, variant thumb/v7+fp/hard

The newlib version comes from ``_newlib_version.h`` in the compiler's
headers; a compiler without that header has no newlib, and the configure
stops.

``R5_NEWLIB_NANO=ON`` (or the ``r5-nano`` preset) links newlib-nano instead,
with smaller ``printf`` and ``malloc``, through ``--specs=nano.specs``. Not
every toolchain has it: the configure checks for ``libc_nano.a`` in the chosen
variant and stops if it is missing. The Vitis toolchains do not have it.

System calls
~~~~~~~~~~~~

newlib needs a handful of system calls (``_write``, ``_read``, ``_sbrk``,
``_close``...) that a bare-metal program has to supply.
``--specs=nosys.specs`` links ``libnosys``, which provides stubs that fail.
The linker then warns, on every link, that ``_close``, ``_lseek``, ``_read``
and ``_write`` are "not implemented and will always fail": those come from
the stubs and are harmless until something calls them.

``_sbrk``, which ``malloc`` uses, is the exception: libnosys's version works.
It grows the heap from the linker symbol ``end`` (see :doc:`memory`) without
any upper limit.

Start files
~~~~~~~~~~~

A normal link adds the compiler's start files around the program:
``crt0.o`` (newlib's entry point, ``_start``), ``crti.o`` and ``crtbegin.o``
before it, ``crtend.o`` and ``crtn.o`` after it.

This firmware has its own entry point (``boot.S`` and ``xil-crt0.S``, see
:doc:`startup`), so it links with ``-nostartfiles``, which drops all five. But
``crti.o``/``crtn.o`` hold the two halves of ``_init`` and ``_fini``, which
newlib's ``__libc_init_array`` calls, and ``crtbegin.o``/``crtend.o`` frame the
constructor and destructor tables. Without them the link fails on ``_init``.

So the four are added back explicitly. At configure time CMake asks the
compiler for their paths (``-print-file-name=crti.o`` and so on, with the CPU
flags, so they come from the same variant as newlib) and rewrites the link
rule so they surround the objects in the right order:

.. code-block:: text

   "<CMAKE_CXX_COMPILER> <FLAGS> <CMAKE_CXX_LINK_FLAGS> <LINK_FLAGS>
    ${CRT_crti} ${CRT_crtbegin} <OBJECTS> -o <TARGET>
    <LINK_LIBRARIES> ${CRT_crtend} ${CRT_crtn}"

This is what Vitis does too, through a specs file.

C++
---

The firmware's own code is C++20; the startup code and the drivers are C.
Three features that need runtime support on bare metal are switched off for
C++:

* ``-fno-exceptions``: no unwinding tables or exception runtime;
* ``-fno-rtti``: no type information, no ``dynamic_cast``/``typeid``;
* ``-fno-threadsafe-statics``: no locks around the initialisation of local
  statics (there is one thread).

The linked image contains nothing from the C++ runtime (``libstdc++``,
``libsupc++``); the only "exception" symbols in it are the CPU exception
handlers from the BSP. Global constructors work: they are called by
``__libc_init_array`` before ``main()`` (see :doc:`startup`).

The drivers' headers have ``extern "C"`` guards so C++ can include them.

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
   * - ``uscope_firmware_r5_0``, ``uscope_firmware_r5_1``
     - One executable per core, made by ``add_r5_firmware(<core>)``. Each
       compiles ``src/main.cpp``, ``src/core`` and ``src/hal`` with
       ``R5_CORE=<core>``, because the IPI channel and the GIC routing depend
       on it, and links with ``linker/r5_<core>.ld``.
   * - ``docs``
     - This documentation, when ``sphinx-build`` is installed.

Every executable is linked with:

* ``-T linker/r5_<core>.ld``, and ``-L linker`` so its ``INCLUDE
  r5_sections.ld`` is found;
* ``-ffunction-sections -fdata-sections`` at compile time and
  ``-Wl,--gc-sections`` at link time, which drop unused functions and data;
* ``-Wl,-Map=...``, a map file next to the ELF;
* ``-lm``;
* the linker scripts as ``LINK_DEPENDS``, so editing them relinks.

A post-build step prints the image size:

.. code-block:: text

      text    data     bss     dec     hex filename
      6064     456   25020   31540    7b34 uscope_firmware_r5_0.elf

Presets
-------

``CMakePresets.json`` has two configure and build presets, both with Ninja and
``Release``:

* ``r5``: full newlib, build directory ``build/``;
* ``r5-nano``: newlib-nano, build directory ``build-nano/``.

CLion, VS Code (CMake Tools) and Qt Creator read the presets directly.
