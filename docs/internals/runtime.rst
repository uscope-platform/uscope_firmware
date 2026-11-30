C library and runtime
=====================

The firmware links newlib and parts of the C++ runtime from the toolchain
(see :doc:`build`). ``src/runtime`` adapts them to the firmware's one rule:
**no memory allocation at run time**.

No allocation at run time
-------------------------

Every object has a fixed place, decided at link time: in ``.data``,
``.bss``, or on a stack. There is no heap. Memory use is known from the map
file, and nothing can fragment or run out while the core runs.

The rule is enforced in three layers.

1. Firmware code that allocates does not link
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Every executable is linked with ``-Wl,--wrap=<name>`` for each allocation
function. The linker then resolves every reference to ``<name>`` from an
object file to ``__wrap_<name>`` instead. No ``__wrap_`` symbol exists, so any
call that survives compilation fails the link at the call site:

.. code-block:: text

   r5_0.cpp.obj: in function `setup()':
   r5_0.cpp:(.text._Z5setupv+0x8): undefined reference to `__wrap__Znwj'
   r5_0.cpp:(.text._Z5setupv+0x20): undefined reference to `__wrap_malloc'

The wrapped symbols, from ``R5_NO_ALLOC_SYMBOLS`` in ``CMakeLists.txt``:

.. list-table::
   :header-rows: 1
   :widths: 45 55

   * - Symbol
     - Function
   * - ``malloc``, ``calloc``, ``realloc``
     - the C allocation functions
   * - ``memalign``, ``aligned_alloc``, ``posix_memalign``
     - aligned allocation
   * - ``_Znwj``, ``_Znaj``
     - ``operator new(size_t)``, ``operator new[](size_t)``
   * - ``_ZnwjRKSt9nothrow_t``, ``_ZnajRKSt9nothrow_t``
     - the same with ``std::nothrow``
   * - ``_ZnwjSt11align_val_t``, ``_ZnajSt11align_val_t``
     - the same with ``std::align_val_t`` (over-aligned types)
   * - ``_ZnwjSt11align_val_tRKSt9nothrow_t``, ``_ZnajSt11align_val_tRKSt9nothrow_t``
     - both

The C++ names are the ARM EABI manglings, where ``std::size_t`` is
``unsigned int`` (``j``). ``__wrap__Znwj`` in an error is therefore
``operator new``. ``arm-none-eabi-c++filt _Znwj`` translates any of them.

Consequences for code:

* ``new T`` and ``new T[n]`` do not link. Placement new, ``new (buffer) T``,
  does: it is an inline function in ``<new>`` that allocates nothing.
* Standard containers and anything else that allocates (``std::vector``,
  ``std::string``, ``std::function`` with a large target...) do not link.
  ``std::array``, ``std::span``, ``std::optional`` and the like do.
* GCC may remove an allocation whose result is never used: C allows it for
  ``malloc``/``free`` pairs, C++ for ``new`` expressions. Such code then links,
  harmlessly, because nothing is allocated.
* An error points at the function that called the allocator. When that is
  library code, ``-Wl,--trace-symbol=<name>`` (``-Wl,-y,<name>``) lists every
  object that refers to ``<name>``.

2. The C library's own allocation fails cleanly
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Inside newlib, allocation goes through the *reentrant* functions,
``_malloc_r`` and friends, which are not wrapped. ``src/runtime/no_alloc.c``
defines them:

.. list-table::
   :header-rows: 1
   :widths: 40 60

   * - Function
     - Behaviour
   * - ``_malloc_r``, ``_calloc_r``, ``_realloc_r``, ``_memalign_r``
     - return ``NULL`` and set ``errno`` to ``ENOMEM``
   * - ``_free_r``, ``free``
     - do nothing

Most of newlib copes with a failed allocation:

* **stdio** allocates a buffer for a stream on first use; when that fails it
  runs the stream unbuffered.
* Integer and string formatting (``snprintf("%d")``, ``"%s"``, ``"%x"``...)
  needs no allocation.

The exception is newlib's **floating-point text conversion**: its
``_dtoa_r`` (number to text) and ``strtod``/``atof`` (text to number) build
their big numbers with ``_Balloc``, which allocates; when that fails, an
internal assertion fails, which calls ``abort()``, which stops the core.
Formatting is not affected: the firmware's ``printf`` family is not newlib's
(see "Formatted output" below) and formats floating point without
allocating. Parsing is: ``strtod``, ``atof`` and ``scanf("%f")`` must not be
used (see :doc:`limitations`).

3. There is no heap
~~~~~~~~~~~~~~~~~~~

``_sbrk``, the system call newlib's allocator would grow the heap with,
always fails with ``ENOMEM``. The linker scripts have no ``.heap`` section.

``operator delete``
~~~~~~~~~~~~~~~~~~~

``src/runtime/no_alloc_new.cpp`` defines every ``operator delete`` as a
function that does nothing. They are still needed: a class with a virtual
destructor gets a *deleting destructor*, which calls ``operator delete``,
whether or not anything is ever deleted.

System calls
------------

newlib reaches the outside world through a handful of system calls.
``src/runtime/syscalls.c`` provides them for a firmware whose only streams are
stdin, stdout and stderr:

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Call
     - Behaviour
   * - ``_write``
     - stdout and stderr: appended to the **log area** of the shared memory
       window (``shm_log_write()``, see :doc:`shared_memory`). Any other
       descriptor: ``EBADF``.
   * - ``_read``
     - stdin: always end of file. Linux sends data through the window, not a
       stream. Any other descriptor: ``EBADF``.
   * - ``_close``
     - ``-1``, ``EBADF``: there are no files to close.
   * - ``_lseek``
     - ``-1``, ``ESPIPE``: streams cannot seek.
   * - ``_fstat``
     - stdin, stdout, stderr: a character device (``S_IFCHR``), like a
       terminal.
   * - ``_isatty``
     - ``1`` for stdin, stdout, stderr.
   * - ``_exit``, ``exit()``
     - ``panic()``: the core stops and records why (:doc:`crashes`).
   * - ``abort()``
     - ``panic()``.
   * - ``_gettimeofday``
     - the real time clock Linux keeps (``src/hal/rtc.h``): seconds since
       1970, UTC, ``tv_usec`` always 0. ``time()`` and ``gettimeofday()``
       use it.

The time has one-second resolution and jumps when Linux corrects the clock:
it is for printing dates. Intervals are measured with ``ttc_now()`` on R5_0
(:doc:`scheduler`). ``_times`` is not provided: ``clock()`` links to
libnosys's stub and returns ``-1``.

Formatted output
----------------

The ``printf`` family is **eyalroz/printf** (``third_party/printf``,
v6.4.0, MIT, unmodified), not newlib's: it formats into a callback, with no
``FILE`` layer and no allocation, floating point included, in about 6.5 KB.
newlib's needs the allocator for floating point and is about four times the
size.

Configuration
~~~~~~~~~~~~~

``src/runtime/printf_config.h``, read by the library because the build
defines ``PRINTF_INCLUDE_CONFIG_H=1``:

.. list-table::
   :header-rows: 1
   :widths: 45 10 45

   * - Option
     - Value
     - Effect
   * - ``PRINTF_SUPPORT_DECIMAL_SPECIFIERS``
     - 1
     - ``%f``, ``%F``
   * - ``PRINTF_SUPPORT_EXPONENTIAL_SPECIFIERS``
     - 1
     - ``%e``, ``%E``, ``%g``, ``%G``
   * - ``PRINTF_SUPPORT_LONG_LONG``
     - 1
     - ``%lld``, ``%llx``...
   * - ``PRINTF_USE_DOUBLE_INTERNALLY``
     - 1
     - floating point computed in ``double``, which the R5F's FPU does in
       hardware
   * - ``PRINTF_SUPPORT_WRITEBACK_SPECIFIER``
     - 0
     - ``%n``, which writes the character count through a pointer argument,
       is off
   * - ``PRINTF_SUPPORT_MSVC_STYLE_INTEGER_SPECIFIERS``
     - 0
     - Microsoft's ``%I8``, ``%I16``... are off
   * - ``PRINTF_ALIAS_STANDARD_FUNCTION_NAMES_SOFT``/``_HARD``
     - 0
     - the library keeps its own names (``printf_``, ``vsnprintf_``,
       ``vfctprintf``...); the standard names come from ``stdio.c``

The other options keep upstream's defaults.

The standard names
~~~~~~~~~~~~~~~~~~

``src/runtime/stdio.c`` defines the standard functions on top of the
library:

.. list-table::
   :header-rows: 1
   :widths: 45 55

   * - Functions
     - Output
   * - ``printf``, ``vprintf``, ``puts``, ``putchar``
     - stdout, i.e. the log area
   * - ``fprintf``, ``vfprintf``, ``fputs``, ``fputc``, ``fwrite``,
       ``fiprintf``
     - stdout or stderr, both the log area; any other stream fails with
       ``EBADF``
   * - ``sprintf``, ``snprintf``, ``vsprintf``, ``vsnprintf``
     - the caller's buffer

GCC rewrites some ``printf`` calls into ``puts``, ``putchar``, ``fputs`` or
``fwrite``, and ``assert()`` calls ``fiprintf``, hence those. Other stdio
functions (``putc``, ``fflush``, ``fopen``...) are newlib's and bring in its
``FILE`` layer.

Formatted output to stdout and stderr is collected in a 64-byte buffer on the
stack and passed to ``shm_log_write()`` whenever it fills and at the end of
each call, so every call reaches the log as soon as it returns.

* Output written before Linux announces a window has nowhere to go; it is
  counted, and the count appears in the log header once a window exists.
* The log has a single writer and no locking: write to stdout and stderr from
  the background (the event loop and its handlers) only, not from interrupt
  handlers.
