Usage
=====

An application is a set of callbacks registered with the
:cpp:class:`uscope::EventLoop` in ``src/main.cpp``. The loop does the rest:
it sets up the interrupts and the doorbell, gets the shared memory window from
Linux, and calls the application when Linux sends a request.

The example below walks through a complete round trip, from the firmware
handler to the Linux program that drives it.

.. toctree::
   :maxdepth: 2

   echo
