Reading the firmware's output
=============================

Whatever the firmware writes to stdout or stderr, with ``printf``, ``puts``,
``fprintf(stderr, ...)`` and the like, goes to the **log area**, the last
8 KiB of the core's shared memory window, where Linux can read it.

Writing
-------

Plain C stdio works:

.. code-block:: cpp

   #include <cstdio>

   void set_gain(volatile ipc_message &msg, std::size_t, void *)
   {
       printf("gain %lu\n", static_cast<unsigned long>(msg.message_data[0]));
       // ...
   }

* Output appears in the log as soon as the call returns: stdout is
  unbuffered.
* Write from the background only: the event loop and the handlers it calls.
  Not from interrupt handlers, scheduler tasks or the FIQ handler.
* Every common conversion works, floating point included (``%f``, ``%e``,
  ``%g``), except ``%n``. ``putc``, ``fflush`` and the rest of stdio are not
  routed to the log (see :doc:`../internals/runtime`).
* Output written before the core has its window, such as startup messages,
  is kept, up to 1 KiB, and comes first in the log once the window arrives.
  Anything beyond that is lost; the log header counts how many bytes.

Reading
-------

The log area is part of the window, so anything on Linux that maps
``/dev/uscope_shm_<core>`` can read it: it is the last 8 KiB of the mapping
(the window size is in sysfs, ``shm_size_<core>``). It starts with a 16-byte
header:

.. code-block:: c

   struct shm_log {
       uint32_t magic;     /* 0x474F4C55, "ULOG", once the header is valid */
       uint32_t size;      /* bytes in data[]: 8176 */
       uint32_t head;      /* bytes written so far, modulo size << 19 */
       uint32_t lost;      /* bytes written before the window existed */
       uint8_t data[];     /* the ring: output byte n is at data[n % size] */
   };

A reader remembers how far it has read and copies the bytes between there
and ``head``, wrapping around the ring; if the firmware wrote more than 8176
bytes since the last read, the oldest are gone. The details are in
:doc:`../internals/shared_memory`.
