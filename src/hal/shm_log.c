/*
 * shm_log.c - the log area at the end of the shared memory window
 *
 * See struct shm_log in shm.h for the format and the reader's side.
 */

#include <stdint.h>
#include <string.h>

#include "shm.h"

_Static_assert(sizeof(struct shm_log) == 16U, "shm_log header must be 16 bytes");
_Static_assert(SHM_LOG_HEAD_WRAP % SHM_LOG_DATA_SIZE == 0U, "head must wrap at a multiple of size");
_Static_assert(SHM_LOG_HEAD_WRAP > SHM_LOG_DATA_SIZE, "head wrap too small");
_Static_assert(SHM_MIN_SIZE >= 2U * SHM_LOG_SIZE, "window too small for the log area");

static volatile struct shm_log *log_area;   /* NULL until a window is mapped */

/*
 * Output before the first window: startup messages, printed before Linux has
 * sent the window. Kept here and copied into the log when the window comes;
 * what does not fit is counted as lost.
 */
static uint8_t early_log[SHM_EARLY_LOG_SIZE];
static uint32_t early_len;
static uint32_t lost_before_window;

static inline void dmb(void)
{
    __asm__ volatile("dmb" ::: "memory");
}

void shm_log_attach(volatile void *window, size_t size)
{
    volatile struct shm_log *log =
        (volatile struct shm_log *)((volatile uint8_t *)window + size - SHM_LOG_SIZE);

    log->magic = 0U;            /* invalid while the header is rewritten */
    dmb();
    log->size = SHM_LOG_DATA_SIZE;
    log->head = 0U;
    log->lost = lost_before_window;
    dmb();
    log->magic = SHM_LOG_MAGIC;
    dmb();

    lost_before_window = 0U;
    log_area = log;

    /* The output kept from before the window, first in the log */
    if (early_len != 0U) {
        uint32_t n = early_len;

        early_len = 0U;
        shm_log_write(early_log, n);
    }
}

size_t shm_log_write(const void *buf, size_t len)
{
    volatile struct shm_log *log = log_area;
    const uint8_t *src = buf;
    uint32_t head, idx, n;

    if (!log) {
        uint32_t room = SHM_EARLY_LOG_SIZE - early_len;
        uint32_t keep = len < room ? len : room;

        memcpy(&early_log[early_len], buf, keep);
        early_len += keep;
        lost_before_window += len - keep;
        return len;
    }

    head = log->head;
    n = len;

    /* More than the ring holds: only the last SHM_LOG_DATA_SIZE bytes survive */
    if (n > SHM_LOG_DATA_SIZE) {
        uint32_t skip = n - SHM_LOG_DATA_SIZE;

        src += skip;
        head = (uint32_t)(((uint64_t)head + skip) % SHM_LOG_HEAD_WRAP);
        n = SHM_LOG_DATA_SIZE;
    }

    idx = head % SHM_LOG_DATA_SIZE;
    for (uint32_t i = 0; i < n; i++) {
        log->data[idx] = src[i];
        if (++idx == SHM_LOG_DATA_SIZE)
            idx = 0;
    }

    dmb();                      /* the bytes are in memory before head moves */
    log->head = (head + n) % SHM_LOG_HEAD_WRAP;
    return len;
}
