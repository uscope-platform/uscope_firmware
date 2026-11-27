The event loop
==============

``uscope::EventLoop`` (``src/core/event_loop.hpp``, ``.cpp``) is the
firmware's background: it owns the interrupt controller, the doorbell and the
shared memory handshake, and turns "Linux rang" into calls to the
application's handlers. ``main()`` only creates it, registers handlers and
runs it.

API
---

.. cpp:namespace:: uscope

.. cpp:class:: EventLoop

   Not copyable. Constructing one does nothing to the hardware: everything is
   set up by :cpp:func:`run`, so a loop object at namespace scope is fine too,
   whatever the order of static initialisation.

   .. cpp:member:: static constexpr std::size_t max_request_size = 8192

      The largest request type: the application area of the smallest window.
      Defined as ``SHM_MIN_SIZE - SHM_LOG_SIZE``, 16 KiB minus the 8 KiB log
      area (see :doc:`shared_memory`).

   .. cpp:type:: WindowHandler = void (*)(volatile void *window, std::size_t size, void *ctx)

      Called when a new shared memory window has been mapped: at boot, and
      again after the kernel module is reloaded and allocates a new one.
      ``window`` and ``size`` describe its application area.

   .. cpp:function:: template<typename Msg> void on_request(void (*handler)(volatile Msg &msg, void *ctx), void *ctx = nullptr)

      Registers the request handler. A request is a doorbell from Linux that
      is not a window announcement; the handler gets the start of the
      window's application area as a ``volatile Msg &``. ``Msg`` is deduced
      from the handler, and a ``static_assert`` fails the build if
      ``sizeof(Msg) > max_request_size``.

      A later call replaces the handler.

   .. cpp:function:: void on_window(WindowHandler handler, void *ctx = nullptr)

      Registers the window handler. Optional. A later call replaces it.

   .. cpp:function:: void run()

      Declared ``[[noreturn]]``. Sets up the hardware, greets Linux, and
      serves doorbells forever.

Handlers are plain function pointers, with a ``ctx`` pointer passed back to
them for the application's state. Capture-less lambdas convert to function
pointers, but ``on_request`` has to deduce ``Msg`` from a function pointer
type, so pass a named function (or a lambda with an explicit template
argument: ``loop.on_request<Echo>(+[](volatile Echo &e, void *) { ... })``).

No ``std::function``, no heap: handler storage is four pointers in the
object.

``run()``
---------

.. code-block:: cpp

   void EventLoop::run()
   {
       init();
       for (;;) {
           wait_for_doorbell();
           handle_doorbell();
       }
   }

``init()``
~~~~~~~~~~

#. ``shm_mailbox_init()``: empty the mailbox and set the magic. This comes
   first: the module only writes the mailbox once it sees the magic, and only
   in answer to a doorbell from this core, which has not rung yet.
#. ``gic_init()``, ``ipi_init()``: interrupt controller, then the IPI channel
   and its interrupt (see :doc:`interrupts`).
#. ``irq_enable()``: clear ``CPSR.I``. Doorbells are recorded from here on.
#. ``ipi_notify_linux()``: the hello. Linux answers it by announcing the
   window.

``wait_for_doorbell()``
~~~~~~~~~~~~~~~~~~~~~~~

.. code-block:: cpp

   while (!ipi_take())
       __asm__ volatile("wfe");

and, in the IPI interrupt handler (``ipi_irq()``), after recording a doorbell
from Linux:

.. code-block:: c

   rung++;
   __asm__ volatile("sev");

The background never masks interrupts. That matters beyond the doorbell:
future foreground work, driven by its own interrupts, must not see its latency
grow because the background is idling.

The danger in any "check, then sleep" loop is a lost wake-up. The doorbell
arrives after ``ipi_take()`` has found nothing but before the core goes to
sleep; its interrupt is taken and recorded, and then the core sleeps anyway,
leaving the doorbell unserved until some later interrupt. With ``wfi`` the
only cure is to mask IRQs around the check. ``wfe`` (wait for event) avoids it
with the core's **event register**:

* ``sev`` sets the event register;
* ``wfe`` clears it and returns at once if it was set; otherwise it sleeps
  until a wake-up event, such as an unmasked interrupt or a ``sev``.

The two orders of events are both safe:

* **The doorbell arrives during ``wfe``**: the interrupt wakes the core, the
  handler records the doorbell, ``wfe`` returns, ``ipi_take()`` sees it.
* **The doorbell arrives between ``ipi_take()`` and ``wfe``**: the handler's
  ``sev`` sets the event register, so the ``wfe`` that follows returns
  immediately instead of sleeping, and ``ipi_take()`` sees the doorbell.

Wake-ups for any other reason, such as another interrupt, a debug event, or a
``sev`` from the other R5 core (on the R5, ``sev`` may also reach the other
core of the cluster), just go round the loop again: ``ipi_take()`` finds
nothing and the core goes back to sleep.

The same pattern extends to any interrupt that hands work to the background:
post it, then ``sev``.

``handle_doorbell()``
~~~~~~~~~~~~~~~~~~~~~

.. code-block:: cpp

   switch (shm_mailbox_check()) {
   case 1:     // Linux announced a new window
       if (window_handler_)
           window_handler_(shm_base(), shm_app_size(), window_ctx_);
       return;
   case -1:    // announced a window we cannot map: no request either
       return;
   default:    // a request
       break;
   }

   if (request_call_ && shm_base() && shm_app_size() >= max_request_size)
       request_call_(request_handler_, shm_base(), request_ctx_);

   ipi_notify_linux();

* An **announcement** is never answered. The module does not wait for a
  reply to it, and a reply would show up in userspace as a stray doorbell.
* A **request** is always answered, even when there is no handler or no
  window to read it from, so that Linux never waits for a reply that will not
  come.
* The reply's ``dsb`` (in ``ipi_notify()``) orders the handler's writes to the
  window before the doorbell.

Typed handlers
~~~~~~~~~~~~~~

The loop stores a request handler of any message type in two pointers:

.. code-block:: cpp

   using RequestCall = void (*)(void (*handler)(), volatile void *window, void *ctx);

   template <typename Msg>
   static void call_request(void (*handler)(), volatile void *window, void *ctx)
   {
       reinterpret_cast<void (*)(volatile Msg &, void *)>(handler)(
           *static_cast<volatile Msg *>(window), ctx);
   }

``on_request<Msg>()`` stores the handler converted to the generic function
pointer type ``void (*)()``, and ``&call_request<Msg>``, which converts it
back and calls it with the window cast to ``Msg``. C++ guarantees that
converting a function pointer to another function pointer type and back
yields the original pointer, so the round trip is well defined. Each message
type gets its own ``call_request`` instantiation, a few instructions long.

Properties
----------

Where handlers run
   In ``run()``, in System mode, on the 8 KiB system stack, with IRQs
   enabled. Not in interrupt context: they can take as long as they need,
   and doorbells that arrive meanwhile are recorded by the interrupt handler.

One request at a time
   Doorbells that arrive while a handler runs are merged into one
   (``ipi_take()`` reports "at least one"). A doorbell carries no data, so the
   protocol on top must keep one request outstanding per core: Linux writes a
   request, rings, and waits for the reply before writing the next. That is
   what ``shm_echo`` does.

One handler per event
   One request handler and one window handler. Dispatching on a request type,
   if needed, belongs in the application's request handler.

Idle
   Between doorbells the core sleeps in ``wfe``, with interrupts enabled.
