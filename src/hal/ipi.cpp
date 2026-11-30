// ipi.cpp - IPI messages between this R5 core and Linux

#include "ipi.h"

#include <cstddef>
#include <cstdint>

#include "gic.h"
#include "regs/ipi.hpp"

using namespace uscope::regs;

namespace {

static_assert(R5_CORE == 0 || R5_CORE == 1, "R5_CORE must be 0 or 1");
static_assert(sizeof(ipi_msg) == 32, "an IPI message fills one 32-byte buffer");

// Our channel: 1 for R5_0, 2 for R5_1 (see ipi.h); Linux is on channel 7
constexpr unsigned self = R5_CORE + 1;
constexpr unsigned linux_channel = 7;
constexpr auto channel = ipi::channel<self>;
constexpr unsigned channel_irq = R5_CORE == 0 ? ipi::irq_channel1 : ipi::irq_channel2;
constexpr auto buffers = ipi::buffers;
static_assert(IPI_LINUX == ipi::mask({.pl0 = 1}), "Linux is on channel 7, PL0");

constexpr std::uint32_t send_spins = 1'000'000;    // OBS polls before giving up: tens of ms
constexpr std::uint32_t queue_len = 4;              // a power of two
static_assert((queue_len & (queue_len - 1)) == 0);

// One peer we exchange messages with. The queue has one producer, the
// interrupt handler, and one consumer, the background: `head` is only
// written by the former, `tail` by the latter.
struct Peer {
    ipi::Channels who;          // its channel, as our channel's registers see it
    unsigned slot;              // its buffer slot index (ipi::slot())
    ipi_msg queue[queue_len];
    volatile std::uint32_t head;    // messages received
    volatile std::uint32_t tail;    // messages taken

    // Its request to us, and ours to it
    Reg<std::uint32_t> (&rx() const)[8] { return buffers->slot[slot][ipi::slot(self)].request; }
    Reg<std::uint32_t> (&tx() const)[8] { return buffers->slot[ipi::slot(self)][slot].request; }
};

Peer peers[] = {
    {.who = {.pl0 = 1}, .slot = ipi::slot(linux_channel), .queue = {}, .head = 0, .tail = 0},
};

inline void dmb() { __asm__ volatile("dmb" ::: "memory"); }
inline void dsb() { __asm__ volatile("dsb" ::: "memory"); }
inline void sev() { __asm__ volatile("sev" ::: "memory"); }

// The peer behind a channel mask of the C API (IPI_LINUX...)
Peer *find_peer(std::uint32_t mask)
{
    for (Peer &p : peers)
        if (ipi::mask(p.who) == mask)
            return &p;
    return nullptr;
}

constexpr std::size_t msg_words = sizeof(ipi_msg) / 4;

void ipi_irq(void *)
{
    ipi::Channels sources = channel->isr.read() & ~channel->imr.read();

    for (Peer &p : peers) {
        const std::uint32_t head = p.head;

        if (!any(sources & p.who))
            continue;
        sources = sources & ~p.who;

        if (head - p.tail >= queue_len) {
            // Full: leave the doorbell pending, so the sender waits instead
            // of overwriting its buffer, and stop it firing until
            // ipi_receive() makes room and unmasks it
            channel->idr.write(p.who);
            continue;
        }

        // Copy the message before acknowledging: the ack clears the sender's
        // OBS bit, after which it may write its next message. Both are
        // Device accesses, so they happen in program order.
        auto *dst = reinterpret_cast<std::uint32_t *>(&p.queue[head % queue_len]);
        auto &src = p.rx();
        for (std::size_t i = 0; i < msg_words; i++)
            dst[i] = src[i].read();
        channel->isr.write(p.who);
        dmb();                          // the message before the new head
        p.head = head + 1;
    }

    // Nothing else is enabled, but never leave a stray source pending
    if (any(sources))
        channel->isr.write(sources);

    // Set the event register: a background waiting in wfe wakes up, and one
    // about to execute wfe returns at once instead of sleeping through this
    // message
    sev();
}

} // namespace

int ipi_init(void)
{
    ipi::Channels enabled{};

    for (const Peer &p : peers)
        enabled = enabled | p.who;

    channel->idr.write(ipi::all_channels);    // only our peers may ring us
    // Drop what others left pending, but keep our peers' doorbells: Linux
    // sends the window as remoteproc starts the core, possibly before we got
    // here, and its message is still waiting in its buffer
    channel->isr.write(ipi::all_channels & ~enabled);

    if (gic_connect(channel_irq, ipi_irq, nullptr, GIC_PRIO_DEFAULT) != 0)
        return -1;

    channel->ier.write(enabled);
    gic_enable(channel_irq);
    return 0;
}

bool ipi_receive(uint32_t src, struct ipi_msg *msg)
{
    Peer *p = find_peer(src);

    if (!p)
        return false;

    const std::uint32_t tail = p->tail;
    if (tail == p->head)
        return false;

    dmb();                              // the new head before the message
    *msg = p->queue[tail % queue_len];
    dmb();                              // the message before freeing its slot
    p->tail = tail + 1;

    // There is room now: unmask the source in case the queue was full. A
    // doorbell left pending meanwhile fires again at once.
    channel->ier.write(p->who);
    return true;
}

int ipi_send(uint32_t dest, const struct ipi_msg *msg)
{
    Peer *p = find_peer(dest);

    if (!p)
        return -1;

    // Its buffer still holds our previous message until it acknowledges
    for (std::uint32_t spins = 0; ipi_busy(dest); )
        if (++spins == send_spins)
            return -1;

    const auto *words = reinterpret_cast<const std::uint32_t *>(msg);
    auto &dst = p->tx();
    for (std::size_t i = 0; i < msg_words; i++)
        dst[i].write(words[i]);

    // The message, and whatever was written to shared memory before it, must
    // be visible before the doorbell
    dsb();
    channel->trig.write(p->who);
    return 0;
}

bool ipi_busy(uint32_t dest)
{
    return any(channel->obs.read() & ipi::channels(dest));
}
