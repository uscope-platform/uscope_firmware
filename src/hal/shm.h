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
 * Map the window at `base`, `size` bytes, replacing the current one. It must
 * be in DDR_LOW above the TCM (0x40000 - 0x7FFFFFFF), and an MPU region must
 * be a power of two of at least 32 bytes, aligned to its size (true for
 * ucube_lkm's page-order allocations). Returns 0, or -1 if it cannot be mapped.
 */
int shm_init(uintptr_t base, size_t size);

/* Start and size of the window, or NULL / 0 while there is none */
volatile void *shm_base(void);
size_t shm_size(void);

/*
 * Pointer `offset` bytes into the window, or NULL if `len` bytes from there
 * do not fit in it.
 */
volatile void *shm_at(size_t offset, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* SHM_H */
