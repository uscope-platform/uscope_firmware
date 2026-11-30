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

The default build type is ``MinSizeRel`` (``-Os -DNDEBUG``), so a plain
configure builds the same image as the presets. Code has 64 KiB of ATCM, and
size matters more than the last few percent of speed: compiled code is about a
third smaller at ``-Os`` than at ``-O3``. A function that needs speed can ask
for it with ``__attribute__((optimize("O2")))``.

CPU flags
---------

.. code-block:: text

   C, C++:    -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard -mthumb
   assembly:  -mcpu=cortex-r5 -mfpu=vfpv3-d16 -mfloat-abi=hard -marm

* ``-mcpu=cortex-r5``: ARMv7-R, the Cortex-R5 pipeline.
* ``-mfpu=vfpv3-d16``: the R5F's floating point unit, VFPv3 with 16
  double-precision registers.
* ``-mfloat-abi=hard``: floating point arguments are passed in FPU registers.
* ``-mthumb`` for C and C++: **Thumb-2** instructions, a mix of 16- and
  32-bit encodings. Compiled code is about a third smaller than ARM code, at
  nearly the same speed on the R5; a few constructs (conditional execution
  outside ``IT`` blocks, register-shifted operands) take an extra instruction.
  A function can be built as ARM with ``__attribute__((target("arm")))``.
* ``-marm`` for assembly: the startup code, the vector table and the exception
  entry code are ARM, and must be: the core takes exceptions in ARM state
  (``SCTLR.TE = 0``), so the vector table and the code it jumps to are ARM
  instructions.

Calls between the two states need no care: the linker turns a ``bl`` from ARM
code into Thumb code into a ``blx``, which switches state, and function
pointers to Thumb code have bit 0 set, which an indirect call (``blx rN``)
honours. In the image, every call from the assembly into C (``Init_MPU``,
``__libc_init_array``, ``main``, ``IRQInterrupt``, the abort handlers) is a
``blx``, and every vector points at an ARM handler.

Together, ``-Os`` and Thumb-2 make compiled code about half the size of
``-O3`` ARM code. Measured on the firmware's own C and C++ files:

.. list-table::
   :header-rows: 1

   * - Flags
     - Code (bytes)
     - vs ``-O3``, ARM
   * - ``-O3``, ARM
     - 9056
     - (reference)
   * - ``-O2``, ARM
     - 6828
     - −25%
   * - ``-Os``, ARM
     - 5948
     - −34%
   * - ``-O2``, Thumb-2
     - 5450
     - −40%
   * - ``-Os``, Thumb-2
     - 4420
     - −51%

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
``_close``...) that a bare-metal program has to supply. ``src/runtime``
provides them (see :doc:`runtime`). ``--specs=nosys.specs`` links
``libnosys`` for the ones not provided yet (``_gettimeofday``, ``_times``):
its stubs fail, and the linker warns that they are "not implemented and will
always fail" if anything uses them.

``_sbrk`` and the allocator are replaced: the firmware does not allocate at
run time, and ``src/runtime`` makes sure of it (see :doc:`runtime`).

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
* ``-Wl,--wrap=<name>`` for every allocation function, which makes
  allocating code fail to link (:doc:`runtime`);
* the linker scripts as ``LINK_DEPENDS``, so editing them relinks.

A post-build step prints the image size:

.. code-block:: text

      text    data     bss     dec     hex filename
      4580     456   16828   21864    5568 uscope_firmware_r5_0.elf

Presets
-------

``CMakePresets.json`` has two configure and build presets, both with Ninja and
``MinSizeRel``:

* ``r5``: full newlib, build directory ``build/``;
* ``r5-nano``: newlib-nano, build directory ``build-nano/``.

CLion, VS Code (CMake Tools) and Qt Creator read the presets directly.
