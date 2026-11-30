Usage
=====

An application is a set of message handlers registered with the
:cpp:class:`uscope::EventLoop` in ``src/app/r5_<core>.cpp``. The loop does the rest:
it sets up the interrupts and the IPI channel, maps the shared memory window
Linux sends it, and calls the application when Linux sends a request.

The echo example walks through a complete round trip, from the firmware
handler to the Linux program that drives it; the next page shows how to read
what the firmware prints.

.. toctree::
   :maxdepth: 2

   echo
   output
