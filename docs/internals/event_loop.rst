The event loop
==============

``uscope::EventLoop`` (``src/core/event_loop.hpp``) is the firmware's
background: it sets up the interrupt controller and the IPI channel, maps the
shared memory window Linux sends, and calls the application's handler for
each request. ``main()`` creates it, registers handlers and runs it.

API
---

.. cpp:namespace:: uscope

.. cpp:class:: EventLoop

   Not copyable. Constructing one does nothing to the hardware: everything is
   set up by :cpp:func:`run`.

   .. cpp:type:: Handler = void (*)(volatile ipc_message &msg, std::size_t capacity, void *ctx)

      Handler for one message type. ``msg`` is the request, at the start of
      the window's application area; the handler writes its reply over it:
      ``message_type``, ``message_size`` and ``message_data``. ``capacity``
      is how many bytes of ``message_data`` the reply may use. A handler that
      leaves the header alone replies with the same type and size.

   .. cpp:member:: static constexpr std::size_t max_handlers = 16

      The most message types that can have a handler at once.

   .. cpp:function:: bool on_message(std::uint32_t type, Handler handler, void *ctx = nullptr)

      Calls ``handler`` for requests whose ``message_type`` is ``type``.
      Register before :cpp:func:`run`; a later call for the same type
      replaces its handler. Returns ``false`` if the table is full or
      ``type`` is reserved: ``IPC_MSG_VERSION`` or ``IPC_MSG_ERROR``.

   .. cpp:function:: void set_version(const char *text)

      Sets the text the loop answers ``IPC_MSG_VERSION`` with, instead of the
      git commit the firmware was built from. The text is not copied: pass a
      string literal, or anything that lives as long as the loop.
      ``nullptr`` restores the git commit. Either way the reply ends with
      `` (TCM)`` or `` (DDR)``.

   .. cpp:function:: void set_watchdog(std::uint32_t timeout_ms, wdt_action action = WDT_ACTION_IRQ, std::uint8_t priority = watchdog_priority)

      Runs the LPD watchdog with ``timeout_ms``, kicked by the loop every time
      it wakes up (see :doc:`watchdog`). Call before :cpp:func:`run`, which
      panics (``abort()`` reason) if the watchdog cannot be started. Off by
      default.

   .. cpp:member:: static constexpr std::uint8_t watchdog_priority = 0x40

      GIC priority of the watchdog interrupt: strictly above the scheduler
      tick's (``0x80``), so it preempts a task.

   .. cpp:function:: void supervise_r5_1(std::uint32_t timeout_ms, Supervisor::Handler on_stall = nullptr, void *ctx = nullptr)

      R5_0 only: watches R5_1's heartbeat. When R5_1's event loop has not
      gone round for ``timeout_ms`` (4 to 10 000), it calls
      ``on_stall(ctx)``, if given, then tells Linux, which treats R5_1 as
      crashed. Call before :cpp:func:`run`, which panics (``abort()``
      reason) if it cannot be started, or on R5_1. Off by default. See
      :doc:`watchdog`.

   .. cpp:member:: static constexpr std::uint8_t wake_priority = 0xE0

      GIC priority of ``GIC_SGI_WAKE``, the software interrupt another core
      sends to wake this loop: below every other interrupt.

   .. cpp:function:: void run()

      Declared ``[[noreturn]]``. Sets up the hardware and serves Linux's
      messages forever.

Handlers are plain function pointers, with a ``ctx`` pointer passed back to
them for the application's state; capture-less lambdas convert to them.

Messages
--------

A request is a ``struct ipc_message`` (``src/core/ipc.h``, plain C, so
Linux userspace can include it):

.. code-block:: c

   struct ipc_message {
       uint32_t message_type;      /* picks the handler */
       uint32_t message_size;      /* bytes in message_data[], header excluded */
       uint32_t message_data[];    /* payload, message_size bytes */
   };

The payload's length is variable, up to the window's application area minus
the 8-byte header: at least 8184 bytes.

Two types are reserved, and answered by the loop itself:

``IPC_MSG_VERSION`` (``0``)
   The reply's payload is the firmware's version as ASCII text,
   ``message_size`` bytes, not NUL-terminated: the text ``main()`` gave
   :cpp:func:`set_version`, or else the git commit the firmware was built
   from (``git describe --always --dirty``), followed by where the image
   runs: `` (TCM)`` or `` (DDR)``, e.g. ``cbe60af0c1d2 (TCM)``. The loop also
   writes ``version: <text>`` to the log. The request's size and data are
   ignored.

``IPC_MSG_ERROR`` (``0xFFFFFFFF``)
   The reply to a request the loop could not serve, with ``message_size`` 8
   (below).

The error reply's data:

.. list-table::
   :header-rows: 1

   * - ``message_data[0]``
     - Meaning
   * - ``IPC_ERR_UNKNOWN_TYPE`` (1)
     - No handler for that type.
   * - ``IPC_ERR_BAD_SIZE`` (2)
     - ``message_size`` is larger than the window allows.

``message_data[1]`` is the type of the refused request.

How it works
------------

* ``run()`` sets up the GIC and the IPI channel, lets in ``GIC_SGI_WAKE``,
  starts the watchdog and the supervisor if asked to, sets the heartbeat's
  magic, enables IRQs, then waits for IPI messages in ``wfe``. The IPI
  interrupt queues each message and executes ``sev``, so a message arriving
  just before ``wfe`` is not missed.
* Every time the loop wakes, it counts the wake-up in the core's heartbeat,
  kicks the watchdog and polls the supervisor, if set, then checks for a
  message.
* ``IPI_MSG_SHM_WINDOW`` maps the window (see :doc:`shared_memory`); it is
  not answered.
* ``IPI_MSG_DOORBELL`` is a request: the loop calls its handler, or replies
  ``IPC_MSG_ERROR``, then rings Linux back. A request is always answered,
  even without a window, so Linux never waits for a reply that will not come.
  ``ipi_send()``'s ``dsb`` makes the reply visible before the doorbell.

Properties
----------

Where handlers run
   In ``run()``, in System mode, on the system stack, with IRQs
   enabled. Not in interrupt context: they can take as long as they need,
   and messages that arrive meanwhile are queued by the interrupt handler.

One request at a time
   The request itself is in the window, and there is one window, so the
   protocol on top must keep one request outstanding per core: Linux writes a
   request, rings, and waits for the reply before writing the next.

One handler per type
   The loop dispatches on ``message_type``; a handler that wants finer
   dispatching does it on its own payload.

Idle
   Between messages the core sleeps in ``wfe``, with interrupts enabled. Any
   interrupt wakes it, the other core's ``GIC_SGI_WAKE`` included; the loop
   then counts, kicks the watchdog, polls the supervisor, if set, and checks
   for a message.
