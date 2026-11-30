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

   .. cpp:function:: void run()

      Declared ``[[noreturn]]``. Sets up the hardware and serves Linux's
      messages forever.

Handlers are plain function pointers, with a ``ctx`` pointer passed back to
them for the application's state; capture-less lambdas convert to them. No
``std::function``, no heap: the handlers live in a fixed table of
``max_handlers`` entries in the object, searched linearly.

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

The payload's length is variable: the window's application area minus the
8-byte header, so at least 8184 bytes (windows are at least 16 KiB, minus
the 8 KiB log area). The same structure is meant for the messages between
the two cores.

Two types are reserved, and answered by the loop itself:

``IPC_MSG_VERSION`` (``0``)
   The reply's payload is the firmware's version as ASCII text,
   ``message_size`` bytes, not NUL-terminated: the text ``main()`` gave
   :cpp:func:`set_version`, or else the git commit the firmware was built
   from, followed by where the image runs: `` (TCM)`` or `` (DDR)`` (with
   ``R5_DDR=ON``), e.g. ``cbe60af0c1d2 (TCM)``. The loop also writes
   ``version: <text>`` to the log. The request's size and data are ignored. Every firmware built on
   the loop answers it, so Linux can always ask what is running.

``IPC_MSG_ERROR`` (``0xFFFFFFFF``)
   The reply to a request the loop could not serve, with ``message_size`` 8
   (below).

The git commit is ``git describe --always --dirty --abbrev=12`` of the
source tree, for example ``62e66e8ad5b7`` or ``62e66e8ad5b7-dirty`` with
uncommitted changes. ``cmake/git_version.cmake`` writes it into
``build/generated/git_version.h`` at every build, and rewrites the file only
when the version changes, so an unchanged tree rebuilds nothing. Without git,
or outside a repository, it is ``unknown``. The memory suffix comes from
CMake too: the firmware is compiled with ``R5_DDR=1`` when it is linked
into the DDR carve-out, ``R5_DDR=0`` otherwise.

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

``map_window()`` maps the window unless it is the one already mapped (see
:doc:`shared_memory`). ``serve_request()``:

.. code-block:: cpp

   if (shm_base()) {
       volatile ipc_message &msg = *static_cast<volatile ipc_message *>(shm_base());
       std::size_t capacity = shm_app_size() - IPC_HEADER_SIZE;

       if (type == IPC_MSG_VERSION)
           reply_version(msg, capacity);
       else if (msg.message_size > capacity)
           reply_error(msg, IPC_ERR_BAD_SIZE, type);
       else if ((e = find(type)) != nullptr)
           e->handler(msg, capacity, e->ctx);
       else
           reply_error(msg, IPC_ERR_UNKNOWN_TYPE, type);
   }

   ipi_send_cmd(IPI_LINUX, IPI_MSG_DOORBELL);

* A **window** is never answered. The module does not wait for a reply.
* A **request** is always answered, so that Linux never waits for a reply
  that will not come: by its handler, with ``IPC_MSG_ERROR`` if there is
  none or the size does not fit, and with the message untouched if there is
  no window to read it from (only if the window could not be sent).
* The reply's ``dsb`` (in ``ipi_send()``) orders the handler's writes to the
  window before the doorbell.
* The type of each message is in the message: the request path never checks
  whether the window changed.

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

One handler per type
   The loop dispatches on ``message_type``; a handler that wants finer
   dispatching does it on its own payload.

Idle
   Between messages the core sleeps in ``wfe``, with interrupts enabled.
