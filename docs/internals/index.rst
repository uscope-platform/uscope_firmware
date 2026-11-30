Internals
=========

How the firmware is built, how a core gets from reset to ``main()``, where
everything sits in memory, and how the core and Linux find and talk to each
other. Every number on these pages comes from the source or from a build of
it; where the build is quoted (addresses, sizes), it is the R5_0 image of the
skeleton without any application, and the exact values move as code is added.

.. toctree::
   :maxdepth: 2

   architecture
   build
   runtime
   startup
   memory
   crashes
   interrupts
   shared_memory
   event_loop
   scheduler
   limitations
