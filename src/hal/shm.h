/*
 * shm.h - shared memory window between this R5 core and Linux
 *
 * ucube_lkm allocates one window per core in DDR (dma_alloc_coherent, 1 MiB
 * by default) when it loads, so its address is only known at run time. The
 * module announces it through a mailbox in this core's TCM:
 *
 *   struct shm_mailbox, last 12 bytes of BTCM
 *     local  0x2FFF4 (both cores)
 *     global 0xFFE2FFF4 (R5_0), 0xFFEBFFF4 (R5_1), written by ucube_lkm
 *
 * Handshake:
 *   1. shm_mailbox_init(): the firmware clears addr/size and then writes
 *      SHM_MAILBOX_MAGIC, which tells the module this firmware has a mailbox.
 *      It then rings Linux.
 *   2. Whenever this core rings and the mailbox does not hold the current
 *      window, the module writes size, then addr, and rings back. That covers
 *      the first doorbell after boot and a module reload (on load, the module
 *      rings every core, so a running one rings back and gets the new window).
 *   3. On each doorbell from Linux, shm_mailbox_check() maps a new window if
 *      the mailbox changed.
 *
 * The R5 is not cache coherent with the APU, so the window is mapped as
 * normal non-cacheable memory with an MPU region: plain loads and stores
 * through volatile pointers see what Linux wrote, with no cache maintenance.
 * Order writes before ringing Linux; ipi_notify() already does this with a dsb.
 *
 * Window layout (windows are at least SHM_MIN_SIZE, 16 KiB):
 *
 *   0                      size - SHM_LOG_SIZE                     size
 *   | application area     | log area: struct shm_log + ring buffer |
 *
 * The application area is the application's (requests and answers); the log
 * area receives everything the firmware writes to stdout and stderr (see
 * shm_log_write()).
 */

#ifndef SHM_H
#define SHM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Must match ucube_lkm (ucube_lkm.h) */
#define SHM_MAILBOX_MAGIC   0x55534D42U     /* "USMB" */

struct shm_mailbox {
    uint32_t magic;     /* written by the firmware: mailbox present */
    uint32_t addr;      /* written by Linux, last: window address, 0 = none yet */
    uint32_t size;      /* written by Linux, before addr: window size in bytes */
};

/* Empty the mailbox and offer it to Linux. Call before the first doorbell. */
void shm_mailbox_init(void);

/*
 * Map the window announced in the mailbox, if it changed since the last
 * call. Returns 1 if a new window was mapped, 0 if nothing changed, -1 if the
 * announced window cannot be used. A window that fails the checks in
 * shm_init() leaves the previous one mapped, and is reported only once.
 */
int shm_mailbox_check(void);

/*
 * Map the window at `base`, `size` bytes, replacing the current one, and set
 * up its log area. It must be in DDR_LOW above the TCM (0x40000 -
 * 0x7FFFFFFF), at least SHM_MIN_SIZE, and, being one MPU region, a power of
 * two aligned to its size (true for ucube_lkm's windows). Returns 0, or -1 if
 * it cannot be mapped.
 */
int shm_init(uintptr_t base, size_t size);

/* Smallest window accepted: the log area plus as much for the application */
#define SHM_MIN_SIZE        16384U

/* Start and size of the window, or NULL / 0 while there is none */
volatile void *shm_base(void);
size_t shm_size(void);

/* Size of the application area, at the start of the window, or 0 */
size_t shm_app_size(void);

/*
 * Pointer `offset` bytes into the application area, or NULL if `len` bytes
 * from there do not fit in it.
 */
volatile void *shm_at(size_t offset, size_t len);

/* ---- log area ----------------------------------------------------------- */

#define SHM_LOG_SIZE        8192U           /* the last 8 KiB of the window */
#define SHM_LOG_MAGIC       0x474F4C55U     /* "ULOG" */

/*
 * Start of the log area. A ring buffer with a single writer, the firmware,
 * and any number of readers on the Linux side:
 *
 * - `head` counts the bytes ever written, modulo SHM_LOG_HEAD_WRAP (a
 *   multiple of `size` below 2^32, so it wraps without a jump). Byte n of the
 *   output is at data[n % size].
 * - The firmware copies the bytes into data[], then advances head.
 * - A reader keeps its own position `tail`: (head - tail) mod
 *   SHM_LOG_HEAD_WRAP bytes are new; if that exceeds `size`, the oldest
 *   were overwritten before it read them.
 * - `lost` counts bytes written before any window existed, which had nowhere
 *   to go.
 *
 * The firmware fills in the header when a window is mapped, writing `magic`
 * last.
 */
struct shm_log {
    uint32_t magic;     /* SHM_LOG_MAGIC once the header is valid */
    uint32_t size;      /* bytes in data[]: SHM_LOG_SIZE - 16 = 8176 */
    uint32_t head;      /* bytes written, modulo SHM_LOG_HEAD_WRAP */
    uint32_t lost;      /* bytes dropped before the window existed */
    uint8_t data[];
};

#define SHM_LOG_DATA_SIZE   (SHM_LOG_SIZE - 16U)
#define SHM_LOG_HEAD_WRAP   (SHM_LOG_DATA_SIZE << 19)

/*
 * Append `len` bytes to the log. Returns `len`: output is never refused.
 * Without a window, the bytes are counted as lost. Call from one context
 * only (the background): the ring has a single writer and no locking.
 */
size_t shm_log_write(const void *buf, size_t len);

/* Set up the log area of a newly mapped window (called by shm_init()) */
void shm_log_attach(volatile void *window, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* SHM_H */
