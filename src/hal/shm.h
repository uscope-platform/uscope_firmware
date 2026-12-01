/*
 * shm.h - shared memory window between this R5 core and Linux
 *
 * ucube_lkm allocates one window per core in DDR (dma_alloc_coherent, 1 MiB
 * by default) when it loads, so its address is only known at run time. The
 * module pushes it with an IPI message (IPI_MSG_SHM_WINDOW, ipi.h) every time
 * remoteproc starts the core, and when it loads if the core is already
 * running, so a running core learns the new window after a reload. The event
 * loop maps it with shm_init().
 *
 * The R5 is not cache coherent with the APU, so the window is mapped as
 * normal non-cacheable memory with an MPU region: plain loads and stores
 * through volatile pointers see what Linux wrote, with no cache maintenance.
 * Order writes before ringing Linux; ipi_send() already does this with a dsb.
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

/* Output kept from before the first window, copied into its log (startup) */
#define SHM_EARLY_LOG_SIZE  1024U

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
 * - `lost` counts bytes written before any window existed that did not fit
 *   in the first SHM_EARLY_LOG_SIZE bytes, which are kept and come first in
 *   the log.
 *
 * The firmware fills in the header when a window is mapped, writing `magic`
 * last.
 */
struct shm_log {
    uint32_t magic;     /* SHM_LOG_MAGIC once the header is valid */
    uint32_t size;      /* bytes in data[]: SHM_LOG_SIZE - 16 = 8176 */
    uint32_t head;      /* bytes written, modulo SHM_LOG_HEAD_WRAP */
    uint32_t lost;      /* bytes dropped before the window existed (past the first 1 KiB) */
    uint8_t data[];
};

#define SHM_LOG_DATA_SIZE   (SHM_LOG_SIZE - 16U)
#define SHM_LOG_HEAD_WRAP   (SHM_LOG_DATA_SIZE << 19)

/*
 * Append `len` bytes to the log. Returns `len`: output is never refused.
 * Without a window, the first SHM_EARLY_LOG_SIZE bytes are kept for the log
 * of the first window, and the rest counted as lost. Call from one context
 * only (the background): the ring has a single writer and no locking.
 */
size_t shm_log_write(const void *buf, size_t len);

/* Set up the log area of a newly mapped window (called by shm_init()) */
void shm_log_attach(volatile void *window, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* SHM_H */
