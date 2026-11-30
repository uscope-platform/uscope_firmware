/*
 * ipi.c - IPI messages between this R5 core and Linux
 */

#include <stddef.h>

#include "gic.h"
#include "ipi.h"

#if R5_CORE == 0
#define IPI_BASE        0xFF310000U         /* IPI channel 1 */
#define IPI_IRQ         65U
#elif R5_CORE == 1
#define IPI_BASE        0xFF320000U         /* IPI channel 2 */
#define IPI_IRQ         66U
#else
#error "R5_CORE must be 0 or 1"
#endif

#define REG32(addr)     (*(volatile uint32_t *)(addr))

#define IPI_TRIG        REG32(IPI_BASE + 0x00)  /* write 1: ring that channel */
#define IPI_OBS         REG32(IPI_BASE + 0x04)  /* 1: our doorbell not yet acked */
#define IPI_ISR         REG32(IPI_BASE + 0x10)  /* who rang us, write 1 to ack */
#define IPI_IMR         REG32(IPI_BASE + 0x14)  /* 1: source masked */
#define IPI_IER         REG32(IPI_BASE + 0x18)  /* write 1: unmask source */
#define IPI_IDR         REG32(IPI_BASE + 0x1C)  /* write 1: mask source */

#define IPI_ALL_SOURCES 0x0F0F0301U             /* every channel bit on ZynqMP */

/*
 * Message buffers: a 512-byte region per buffered channel, a 64-byte slot
 * per destination, the request first. See ipi.h for the indices.
 */
#define IPI_BUF_BASE    0xFF990000U
#define IPI_BUF(owner, target)  (IPI_BUF_BASE + (owner) * 0x200U + (target) * 0x40U)
#define IPI_BUF_IDX_SELF    R5_CORE             /* RPU0 0, RPU1 1 */
#define IPI_BUF_IDX_LINUX   3U                  /* channel 7 */

/* Polls of OBS before ipi_send() gives up: tens of milliseconds */
#define IPI_SEND_SPINS  1000000U

/* Messages received and not yet taken; a power of two */
#define IPI_QUEUE_LEN   4U

_Static_assert(sizeof(struct ipi_msg) == 32U, "an IPI message fills one 32-byte buffer");

/*
 * One peer we exchange messages with. The queue has one producer, the
 * interrupt handler, and one consumer, the background: `head` is only
 * written by the former, `tail` by the latter.
 */
struct ipi_peer {
    uint32_t mask;                  /* its bit in ISR/IER/TRIG/OBS */
    uintptr_t rx_buf;               /* its request buffer to us */
    uintptr_t tx_buf;               /* our request buffer to it */
    struct ipi_msg queue[IPI_QUEUE_LEN];
    volatile uint32_t head;         /* messages received */
    volatile uint32_t tail;         /* messages taken */
};

static struct ipi_peer peers[] = {
    {
        .mask = IPI_LINUX,
        .rx_buf = IPI_BUF(IPI_BUF_IDX_LINUX, IPI_BUF_IDX_SELF),
        .tx_buf = IPI_BUF(IPI_BUF_IDX_SELF, IPI_BUF_IDX_LINUX),
    },
};

#define N_PEERS (sizeof(peers) / sizeof(peers[0]))

static inline void dmb(void)
{
    __asm__ volatile("dmb" ::: "memory");
}

static struct ipi_peer *find_peer(uint32_t mask)
{
    for (size_t i = 0; i < N_PEERS; i++)
        if (peers[i].mask == mask)
            return &peers[i];
    return NULL;
}

static void copy_msg(struct ipi_msg *dst, uintptr_t src)
{
    const volatile uint32_t *s = (const volatile uint32_t *)src;
    uint32_t *d = (uint32_t *)dst;

    for (size_t i = 0; i < sizeof(*dst) / 4U; i++)
        d[i] = s[i];
}

static void ipi_irq(void *unused)
{
    uint32_t sources;

    (void)unused;

    sources = IPI_ISR & ~IPI_IMR;

    for (size_t i = 0; i < N_PEERS; i++) {
        struct ipi_peer *p = &peers[i];
        uint32_t head = p->head;

        if (!(sources & p->mask))
            continue;
        sources &= ~p->mask;

        if (head - p->tail >= IPI_QUEUE_LEN) {
            /*
             * Full: leave the doorbell pending, so the sender waits instead
             * of overwriting its buffer, and stop it firing until
             * ipi_receive() makes room and unmasks it.
             */
            IPI_IDR = p->mask;
            continue;
        }

        /*
         * Copy the message before acknowledging: the ack clears the
         * sender's OBS bit, after which it may write its next message.
         * Both are Device accesses, so they happen in program order.
         */
        copy_msg(&p->queue[head % IPI_QUEUE_LEN], p->rx_buf);
        IPI_ISR = p->mask;
        dmb();                      /* the message before the new head */
        p->head = head + 1U;
    }

    /* Nothing else is enabled, but never leave a stray source pending */
    if (sources)
        IPI_ISR = sources;

    /*
     * Set the event register: a background waiting in wfe wakes up, and one
     * about to execute wfe returns at once instead of sleeping through this
     * message.
     */
    __asm__ volatile("sev" ::: "memory");
}

int ipi_init(void)
{
    uint32_t enabled = 0U;

    for (size_t i = 0; i < N_PEERS; i++)
        enabled |= peers[i].mask;

    IPI_IDR = IPI_ALL_SOURCES;      /* only our peers may ring us */
    /*
     * Drop what others left pending, but keep our peers' doorbells: Linux
     * sends the window as remoteproc starts the core, possibly before we got
     * here, and its message is still waiting in its buffer.
     */
    IPI_ISR = IPI_ALL_SOURCES & ~enabled;

    if (gic_connect(IPI_IRQ, ipi_irq, NULL, GIC_PRIO_DEFAULT) != 0)
        return -1;

    IPI_IER = enabled;
    gic_enable(IPI_IRQ);
    return 0;
}

bool ipi_receive(uint32_t src, struct ipi_msg *msg)
{
    struct ipi_peer *p = find_peer(src);
    uint32_t tail;

    if (!p)
        return false;

    tail = p->tail;
    if (tail == p->head)
        return false;

    dmb();                          /* the new head before the message */
    *msg = p->queue[tail % IPI_QUEUE_LEN];
    dmb();                          /* the message before freeing its slot */
    p->tail = tail + 1U;

    /* There is room now: unmask the source in case the queue was full. A
     * doorbell left pending meanwhile fires again at once. */
    IPI_IER = p->mask;
    return true;
}

int ipi_send(uint32_t dest, const struct ipi_msg *msg)
{
    struct ipi_peer *p = find_peer(dest);
    volatile uint32_t *buf;
    const uint32_t *words = (const uint32_t *)msg;
    uint32_t spins = 0U;

    if (!p)
        return -1;

    /* Its buffer still holds our previous message until it acknowledges */
    while (ipi_busy(dest)) {
        if (++spins == IPI_SEND_SPINS)
            return -1;
    }

    buf = (volatile uint32_t *)p->tx_buf;
    for (size_t i = 0; i < sizeof(*msg) / 4U; i++)
        buf[i] = words[i];

    /* The message, and whatever was written to shared memory before it, must
     * be visible before the doorbell */
    __asm__ volatile("dsb" ::: "memory");
    IPI_TRIG = dest;
    return 0;
}

bool ipi_busy(uint32_t dest)
{
    return (IPI_OBS & dest) != 0U;
}
