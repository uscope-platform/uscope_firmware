/*
 * shm.c - shared memory window between this R5 core and Linux
 */

#include "shm.h"
#include "xil_mpu.h"
#include "xreg_cortexr5.h"
#include "xstatus.h"

/* R5 local addresses below this are TCM, so DDR there is out of reach */
#define SHM_MIN_ADDR    0x00040000U
/* End of DDR_LOW, the only DDR the R5 can address */
#define SHM_END_ADDR    0x80000000U

#define SHM_ATTRIB      (NORM_SHARED_NCACHE | PRIV_RW_USER_RW | EXECUTE_NEVER)

/* In its own section, placed at the end of BTCM by the linker script */
__attribute__((section(".shm_mailbox"), used))
static volatile struct shm_mailbox mailbox;

static volatile uint8_t *shm_window;
static size_t shm_window_size;
static uint32_t shm_region = 0xFFU;     /* MPU region of the window, 0xFF = none */

static inline void dmb(void)
{
    __asm__ volatile("dmb" ::: "memory");
}

void shm_mailbox_init(void)
{
    mailbox.addr = 0U;
    mailbox.size = 0U;
    dmb();
    mailbox.magic = SHM_MAILBOX_MAGIC;  /* last: the mailbox is now empty and valid */
    dmb();
}

int shm_mailbox_check(void)
{
    /* Last announcement we could not use, so it is rejected only once */
    static uint32_t rejected_addr, rejected_size;
    uint32_t addr = mailbox.addr;
    uint32_t size;

    if (addr == 0U)
        return 0;

    dmb();                  /* Linux writes size before addr: read it after */
    size = mailbox.size;

    if (addr == (uintptr_t)shm_window && size == shm_window_size)
        return 0;
    if (addr == rejected_addr && size == rejected_size)
        return 0;

    if (shm_init(addr, size) != 0) {
        rejected_addr = addr;
        rejected_size = size;
        return -1;
    }
    return 1;
}

int shm_init(uintptr_t base, size_t size)
{
    /* MPU region: power of two, aligned to its size; room for the log area */
    if (size < SHM_MIN_SIZE || (size & (size - 1U)) != 0U || (base & (size - 1U)) != 0U)
        return -1;
    if (base < SHM_MIN_ADDR || base > SHM_END_ADDR - size)
        return -1;

    /* Reuse the window's MPU region, so remapping does not use up regions */
    if (shm_region == 0xFFU) {
        shm_region = Xil_GetNextMPURegion();
        if (shm_region == 0xFFU)
            return -1;
    } else {
        Xil_DisableMPURegionByRegNum(shm_region);
    }

    shm_window = NULL;
    shm_window_size = 0U;

    /*
     * The window's region has a higher number than the cacheable DDR region
     * Init_MPU() set up, so it overrides it. Execute-never: it is data.
     */
    if (Xil_SetMPURegionByRegNum(shm_region, (INTPTR)base, size, SHM_ATTRIB) != XST_SUCCESS)
        return -1;

    shm_window = (volatile uint8_t *)base;
    shm_window_size = size;
    shm_log_attach(shm_window, size);
    return 0;
}

volatile void *shm_base(void)
{
    return shm_window;
}

size_t shm_size(void)
{
    return shm_window_size;
}

size_t shm_app_size(void)
{
    return shm_window ? shm_window_size - SHM_LOG_SIZE : 0U;
}

volatile void *shm_at(size_t offset, size_t len)
{
    size_t app = shm_app_size();

    if (!shm_window || offset > app || len > app - offset)
        return NULL;
    return shm_window + offset;
}
