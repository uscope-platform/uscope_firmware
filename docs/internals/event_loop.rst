The event loop
==============

``uscope::EventLoop`` (``src/core/event_loop.hpp``, ``.cpp``) is the
firmware's background: it owns the interrupt controller, the IPI messages and
the shared memory window Linux pushes through them, and turns Linux's
messages into calls to the application's handlers. ``main()`` only creates it, registers handlers and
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

      Registers the request handler. A request is an ``IPI_MSG_DOORBELL``
      message from Linux; the handler gets the start of the
      window's application area as a ``volatile Msg &``. ``Msg`` is deduced
      from the handler, and a ``static_assert`` fails the build if
      ``sizeof(Msg) > max_request_size``.

      A later call replaces the handler.

   .. cpp:function:: void on_window(WindowHandler handler, void *ctx = nullptr)

      Registers the window handler. Optional. A later call replaces it.

   .. cpp:function:: void run()

      Declared ``[[noreturn]]``. Sets up the hardware and serves Linux's
      messages forever.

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
           ipi_msg msg;

           wait_for_message(msg);
           handle_message(msg);
       }
   }

``init()``
~~~~~~~~~~

#. ``gic_init()``, ``ipi_init()``: interrupt controller, then the IPI channel
   and its interrupt (see :doc:`interrupts`). ``ipi_init()`` keeps a message
   Linux already sent: ``ucube_lkm`` sends the window as remoteproc starts
   the core, possibly before the firmware gets here.
#. ``irq_enable()``: clear ``CPSR.I``. Messages are received from here on,
   that pending window first.

The firmware asks Linux for nothing: the window is pushed to it (see
:doc:`shared_memory`).

``wait_for_message()``
~~~~~~~~~~~~~~~~~~~~~~

.. code-block:: cpp

   while (!ipi_receive(IPI_LINUX, &msg))
       __asm__ volatile("wfe");

and, in the IPI interrupt handler (``ipi_irq()``), after queueing a message
from Linux:

.. code-block:: c

   p->head = head + 1;
   __asm__ volatile("sev");

The background never masks interrupts. That matters beyond IPI messages:
future foreground work, driven by its own interrupts, must not see its latency
grow because the background is idling.

The danger in any "check, then sleep" loop is a lost wake-up. The message
arrives after ``ipi_receive()`` has found nothing but before the core goes to
sleep; its interrupt is taken and the message queued, and then the core sleeps
anyway, leaving the message unserved until some later interrupt. With ``wfi`` the
only cure is to mask IRQs around the check. ``wfe`` (wait for event) avoids it
with the core's **event register**:

* ``sev`` sets the event register;
* ``wfe`` clears it and returns at once if it was set; otherwise it sleeps
  until a wake-up event, such as an unmasked interrupt or a ``sev``.

The two orders of events are both safe:

* **The message arrives during ``wfe``**: the interrupt wakes the core, the
  handler queues the message, ``wfe`` returns, ``ipi_receive()`` takes it.
* **The message arrives between ``ipi_receive()`` and ``wfe``**: the handler's
  ``sev`` sets the event register, so the ``wfe`` that follows returns
  immediately instead of sleeping, and ``ipi_receive()`` takes the message.

Wake-ups for any other reason, such as another interrupt, a debug event, or a
``sev`` from the other R5 core (on the R5, ``sev`` may also reach the other
core of the cluster), just go round the loop again: ``ipi_receive()`` finds
nothing and the core goes back to sleep.

The same pattern extends to any interrupt that hands work to the background:
post it, then ``sev``.

``handle_message()``
~~~~~~~~~~~~~~~~~~~~

.. code-block:: cpp

   switch (msg.cmd) {
   case IPI_MSG_SHM_WINDOW:
       map_window(msg.data[0], msg.data[1]);
       break;
   case IPI_MSG_DOORBELL:
       serve_request();
       break;
   default:
       printf("ipi: unknown message 0x%08lx\n", ...);
       break;
   }

``map_window()`` maps the window unless it is the one already mapped, then
calls the window handler (see :doc:`shared_memory`). ``serve_request()``:

.. code-block:: cpp

   if (request_call_ && shm_base() && shm_app_size() >= max_request_size)
       request_call_(request_handler_, shm_base(), request_ctx_);

   ipi_send_cmd(IPI_LINUX, IPI_MSG_DOORBELL);

* A **window** is never answered. The module does not wait for a reply.
* A **request** is always answered, even when there is no handler or no
  window to read it from, so that Linux never waits for a reply that will not
  come.
* The reply's ``dsb`` (in ``ipi_send()``) orders the handler's writes to the
  window before the doorbell.
* The type of each message is in the message: the request path never checks
  whether the window changed.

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
   and messages that arrive meanwhile are queued by the interrupt handler.

One request at a time
   The request itself is in the window, and there is one window, so the
   protocol on top must keep one request outstanding per core: Linux writes a
   request, rings, and waits for the reply before writing the next. That is
   what ``shm_echo`` does. The IPI queue holds 4 messages; when it is full,
   the interrupt handler leaves the next doorbell unacknowledged, so Linux
   waits instead of overwriting a message (see :doc:`interrupts`).

One handler per event
   One request handler and one window handler. Dispatching on a request type,
   if needed, belongs in the application's request handler.

Idle
   Between messages the core sleeps in ``wfe``, with interrupts enabled.
