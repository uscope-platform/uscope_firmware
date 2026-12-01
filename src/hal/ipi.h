/*
 * ipi.h - IPI messages between this R5 core and Linux
 *
 * Each R5 core owns one ZynqMP IPI channel; Linux (ucube_lkm, through the
 * kernel IPI mailbox driver) sits on channel 7. The pairing must match the
 * uScope node's mboxes in the device tree:
 *
 *   core   channel   registers     GIC IRQ   ucube_lkm mailboxes
 *   R5_0   1         0xFF310000    65        tx_0 / rx_0
 *   R5_1   2         0xFF320000    66        tx_1 / rx_1
 *
 * Every doorbell carries a 32-byte message (struct ipi_msg) in the IPI
 * message buffers, so the receiver knows what it is about without looking
 * anywhere else. The messages are the management channel: Linux pushing the
 * shared memory window, and "look at the shared memory" for the
 * application's protocol, whose data stays in the window.
 *
 * The message buffers are 0xFF990000-0xFF990FFF: 512 bytes per buffered
 * channel, a 64-byte slot per destination, request at +0 and response at
 * +0x20, both written by the region's owner. Slot indices: RPU0 0, RPU1 1,
 * APU 2, channel 7 3. So with Linux:
 *
 *   core    Linux -> core (we read)    core -> Linux (we write)
 *   R5_0    0xFF990600                 0xFF9900C0
 *   R5_1    0xFF990640                 0xFF9902C0
 *
 * which are the local_request_region and remote_request_region of
 * ipi_7_to_ipi_1 / ipi_7_to_ipi_2 in the device tree. Responses are unused.
 *
 * Receiving: the interrupt handler copies each message into a small queue
 * and only then acknowledges it. While the queue is full it leaves the
 * doorbell unacknowledged and the source masked, so the sender cannot
 * overwrite a message nobody has read yet; ipi_receive() unmasks it again.
 */

#ifndef IPI_H
#define IPI_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Mask bit of the Linux channel (IPI channel 7) */
#define IPI_LINUX   (1U << 24)

/* One IPI message buffer. Must match ucube_lkm (struct ucube_ipi_msg). */
struct ipi_msg {
    uint32_t cmd;           /* IPI_MSG_* */
    uint32_t data[7];       /* depends on cmd */
};

/*
 * Commands. Shared with ucube_lkm (ucube_lkm.h); the "UI" prefix makes a
 * zeroed or stale buffer easy to tell from a message.
 */
/* Both ways: the application's protocol has something in the shared memory
 * window. No data. */
#define IPI_MSG_DOORBELL    0x55490001U
/* Linux -> R5: the core's shared memory window. data[0] address, data[1]
 * size in bytes. ucube_lkm sends it whenever remoteproc starts the core, and
 * when it loads if the core is already running. */
#define IPI_MSG_SHM_WINDOW  0x55490002U
/* R5 -> Linux: the core has stopped in panic(). data[] is its crash record
 * without the magic: reason, pc, cpsr, lr, sp, fsr, far (panic.h). */
#define IPI_MSG_CRASH       0x55490003U
/* R5_0 -> Linux: the other core stopped answering (R5_0's supervisor,
 * supervisor.hpp). data[0] the core that stalled (1), data[1] how long its
 * heartbeat has not moved, in ms, data[2] its event loop count, data[3] its
 * interrupt count (heartbeat.h). */
#define IPI_MSG_PEER_STALLED 0x55490004U

/*
 * Accept messages from Linux and connect the IPI interrupt. A message Linux
 * sent before this ran (the window, sent as remoteproc starts the core) is
 * kept and received like any other; doorbells from anyone else are dropped.
 * Needs gic_init() first; messages are received once IRQs are enabled
 * (irq_enable()).
 * Returns 0, or -1 if the interrupt could not be connected.
 */
int ipi_init(void);

/*
 * Take the oldest message received from `src` (e.g. IPI_LINUX) into *msg.
 * Returns false if there is none. Call from the background only.
 */
bool ipi_receive(uint32_t src, struct ipi_msg *msg);

/*
 * Send *msg to `dest` (e.g. IPI_LINUX): wait for the previous message to
 * `dest` to be acknowledged, then write the buffer and ring. Returns 0, or -1
 * if the previous one was never acknowledged (nobody listening): *msg is then
 * not sent. Call from the background only.
 */
int ipi_send(uint32_t dest, const struct ipi_msg *msg);

/* True while a message to `dest` has not been acknowledged yet */
bool ipi_busy(uint32_t dest);

static inline int ipi_send_cmd(uint32_t dest, uint32_t cmd)
{
    struct ipi_msg msg = { cmd, { 0 } };

    return ipi_send(dest, &msg);
}

#ifdef __cplusplus
}
#endif

#endif /* IPI_H */
