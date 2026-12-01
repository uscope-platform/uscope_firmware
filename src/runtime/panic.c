/*
 * panic.c - stop the firmware, leaving a record of why (see panic.h)
 */

#include <stddef.h>
#include <stdint.h>

#include "ipi.h"
#include "panic.h"
#include "shm.h"
#include "xil_exception.h"

#define CPSR_MODE_MASK  0x1FU
#define CPSR_MODE_USR   0x10U
#define CPSR_MODE_SYS   0x1FU
#define CPSR_T          (1U << 5)   /* Thumb state */
#define DFSR_WNR        (1U << 11)  /* data abort on a write */

/*
 * Linker script: the bottom of the System stack, the start of BTCM. The 64 KiB
 * below it, between ATCM and BTCM, are unmapped (Init_MPU()): a data abort
 * there is the System stack overflowing.
 */
extern uint8_t _stack_end[];

/*
 * Where the innermost IRQ's frame starts. IRQHandler (asm_vectors.S) starts
 * with stmdb sp!, {r0-r3, r12, lr}: the interrupted lr + 4 is the word just
 * below the IRQ mode sp it was taken with. That is the top of the IRQ stack
 * (linker script), or, for an IRQ that preempted code run through
 * irq_run_nested(), irq_nest_top (irq_nested.S; 0 when nothing is nested).
 */
extern uint8_t __irq_stack[];

/*
 * Linker script: the top of the Abort stack. DataAbortHandler (asm_vectors.S)
 * starts with stmdb sp!, {r0-r3, r12, lr} and returns to that lr - 8: the
 * word just below the top. Aborts do not nest.
 */
extern uint8_t __abort_stack[];
extern uintptr_t irq_nest_top;
#define STACK_OVERFLOW_ZONE 0x10000U

/* Faulting instruction addresses, stored by the BSP's exception entries */
extern uint32_t UndefinedExceptionAddr;
extern uint32_t PrefetchAbortAddr;
extern uint32_t DataAbortAddr;

/* In its own section, placed at the end of BTCM by the linker script */
__attribute__((section(".crash_record"), used))
static volatile struct crash_record crash;

static volatile int panicking;

/* panic_set_data_abort_fixup(): data aborts the application expects */
static data_abort_fixup_t data_abort_fixup;

static const char *const reason_text[] = {
    [PANIC_NONE] = "no reason",
    [PANIC_UNDEFINED_INSTRUCTION] = "undefined instruction",
    [PANIC_PREFETCH_ABORT] = "prefetch abort",
    [PANIC_DATA_ABORT] = "data abort",
    [PANIC_STACK_OVERFLOW] = "stack overflow",
    [PANIC_ABORT] = "abort()",
    [PANIC_EXIT] = "exit()",
    [PANIC_ASSERT] = "assertion failed",
    [PANIC_PURE_VIRTUAL] = "pure virtual function called",
    [PANIC_UNEXPECTED_EXCEPTION] = "unexpected exception",
    [PANIC_WATCHDOG] = "watchdog expired",
};

/* ---- CPU state ------------------------------------------------------------ */

static inline uint32_t read_cpsr(void)
{
    uint32_t v;

    __asm__ volatile("mrs %0, cpsr" : "=r"(v));
    return v;
}

static inline uint32_t read_spsr(void)
{
    uint32_t v;

    __asm__ volatile("mrs %0, spsr" : "=r"(v));
    return v;
}

static inline uint32_t read_sp(void)
{
    uint32_t v;

    __asm__ volatile("mov %0, sp" : "=r"(v));
    return v;
}

static inline uint32_t core_id(void)
{
    uint32_t mpidr;

    __asm__ volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(mpidr));
    return mpidr & 0xFFU;
}

#define READ_CP15(crn, opc2, crm) ({ uint32_t v_; \
    __asm__ volatile("mrc p15, 0, %0, " #crn ", " #crm ", " #opc2 : "=r"(v_)); v_; })

/*
 * sp and lr of another processor mode: switch to it, read them, switch back.
 * User and System mode share them. Called with IRQ and FIQ masked.
 *
 * Every operand is pinned to r0-r4. sp, lr (banked in every mode) and r8-r12
 * (banked in FIQ mode) change meaning at the mode switch: if the compiler
 * kept the saved CPSR in lr, as it once did, "switch back" would load the
 * other mode's lr into the CPSR and leave the core in the wrong mode, on the
 * failing context's stack, which after a stack overflow means an endless
 * series of aborts and no report.
 */
static void banked_sp_lr(uint32_t mode, uint32_t *sp, uint32_t *lr)
{
    register uint32_t saved __asm__("r0");
    register uint32_t tmp __asm__("r1");
    register uint32_t s __asm__("r2");
    register uint32_t l __asm__("r3");
    register uint32_t m __asm__("r4") = mode == CPSR_MODE_USR ? CPSR_MODE_SYS : mode;

    __asm__ volatile(
        "mrs   %[saved], cpsr\n\t"
        "bic   %[tmp], %[saved], #0x1f\n\t"
        "orr   %[tmp], %[tmp], %[mode]\n\t"
        "msr   cpsr_c, %[tmp]\n\t"
        "mov   %[s], sp\n\t"
        "mov   %[l], lr\n\t"
        "msr   cpsr_c, %[saved]\n\t"
        : [saved] "=&r"(saved), [tmp] "=&r"(tmp), [s] "=&r"(s), [l] "=&r"(l)
        : [mode] "r"(m)
        : "memory");

    *sp = s;
    *lr = l;
}

/* ---- report ---------------------------------------------------------------- */

/*
 * A tiny line builder for the report. Deliberately not printf: the crash
 * path must not pull the whole formatter into every image.
 */
struct line {
    char buf[128];
    size_t len;
};

static void put(struct line *l, const char *s)
{
    while (*s && l->len < sizeof(l->buf))
        l->buf[l->len++] = *s++;
}

static void put_hex(struct line *l, uint32_t v)
{
    char h[11] = "0x";

    for (int i = 0; i < 8; i++)
        h[2 + i] = "0123456789abcdef"[(v >> (28 - 4 * i)) & 0xFU];
    h[10] = '\0';
    put(l, h);
}

static void put_dec(struct line *l, int32_t v)
{
    char d[12];
    char *p = &d[sizeof(d) - 1];
    uint32_t u = v < 0 ? 0U - (uint32_t)v : (uint32_t)v;

    *p = '\0';
    do {
        *--p = (char)('0' + u % 10U);
        u /= 10U;
    } while (u);
    if (v < 0)
        *--p = '-';
    put(l, p);
}

static void flush(struct line *l)
{
    shm_log_write(l->buf, l->len);
    l->len = 0;
}

__attribute__((noreturn)) static void halt(void)
{
    __asm__ volatile("cpsid if" ::: "memory");
    for (;;)
        __asm__ volatile("wfi");
}

__attribute__((noreturn)) static void report(uint32_t reason, uint32_t pc, uint32_t cpsr,
                                             uint32_t lr, uint32_t sp, uint32_t fsr,
                                             uint32_t far, const char *detail)
{
    /* The crash record first: it does not depend on the window */
    crash.magic = 0U;
    __asm__ volatile("dmb" ::: "memory");
    crash.reason = reason;
    crash.pc = pc;
    crash.cpsr = cpsr;
    crash.lr = lr;
    crash.sp = sp;
    crash.fsr = fsr;
    crash.far = far;
    __asm__ volatile("dmb" ::: "memory");
    crash.magic = CRASH_RECORD_MAGIC;
    __asm__ volatile("dmb" ::: "memory");

    /* Then the log, if there is a window */
    struct line l = { .len = 0 };

    put(&l, "\n*** R5_");
    put_dec(&l, (int32_t)core_id());
    put(&l, " PANIC: ");
    put(&l, reason < sizeof(reason_text) / sizeof(reason_text[0]) ? reason_text[reason] : "?");
    put(&l, "\n");
    flush(&l);

    put(&l, "    pc ");
    put_hex(&l, pc);
    put(&l, "  lr ");
    put_hex(&l, lr);
    put(&l, "  sp ");
    put_hex(&l, sp);
    put(&l, "  cpsr ");
    put_hex(&l, cpsr);
    put(&l, "\n");
    flush(&l);

    if (fsr || far) {
        put(&l, "    fault status ");
        put_hex(&l, fsr);
        put(&l, "  address ");
        put_hex(&l, far);
        if (reason == PANIC_DATA_ABORT || reason == PANIC_STACK_OVERFLOW)
            put(&l, fsr & DFSR_WNR ? " (write)" : " (read)");
        put(&l, "\n");
        flush(&l);
    }
    if (detail) {
        put(&l, "    ");
        put(&l, detail);
        put(&l, "\n");
        flush(&l);
    }

    /*
     * Last, tell Linux: ucube_lkm logs it, reports it to remoteproc and fails
     * the readers waiting on this core. ipi_send() polls, so it works with
     * IRQs masked; if Linux is not listening it gives up, and the core stops
     * anyway.
     */
    struct ipi_msg msg = {
        .cmd = IPI_MSG_CRASH,
        .data = { reason, pc, cpsr, lr, sp, fsr, far },
    };
    (void)ipi_send(IPI_LINUX, &msg);

    halt();
}

/* A CPU exception: the failing context's registers come from its mode */
__attribute__((noreturn)) static void fault(uint32_t reason, uint32_t pc, uint32_t fsr,
                                            uint32_t far)
{
    uint32_t spsr = read_spsr();
    uint32_t sp, lr;

    __asm__ volatile("cpsid if" ::: "memory");
    if (panicking)
        halt();
    panicking = 1;

    banked_sp_lr(spsr & CPSR_MODE_MASK, &sp, &lr);
    report(reason, pc, spsr, lr, sp, fsr, far, NULL);
}

__attribute__((noreturn)) void panic_from(enum panic_reason reason, uintptr_t caller,
                                          const char *detail)
{
    uint32_t cpsr = read_cpsr();

    __asm__ volatile("cpsid if" ::: "memory");
    if (panicking)
        halt();
    panicking = 1;

    /* pc: where the failing code called in from; bit 0 is the Thumb bit */
    report(reason, (uint32_t)caller & ~1U, cpsr, (uint32_t)caller, read_sp(), 0U, 0U, detail);
}

__attribute__((noreturn)) void panic_interrupted(enum panic_reason reason, const char *detail)
{
    uint32_t spsr = read_spsr();
    uintptr_t frame_top = irq_nest_top ? irq_nest_top : (uintptr_t)__irq_stack;
    /* The IRQ's return address: the saved lr, minus 4 */
    uint32_t pc = *(volatile uint32_t *)(frame_top - 4U) - 4U;
    uint32_t sp, lr;

    __asm__ volatile("cpsid if" ::: "memory");
    if (panicking)
        halt();
    panicking = 1;

    banked_sp_lr(spsr & CPSR_MODE_MASK, &sp, &lr);
    report(reason, pc, spsr, lr, sp, 0U, 0U, detail);
}

__attribute__((noreturn)) void panic(enum panic_reason reason, const char *detail)
{
    panic_from(reason, (uintptr_t)__builtin_return_address(0), detail);
}

/* ---- exception handlers (installed in XExc_VectorTable) ------------------- */

static void on_undefined(void *unused)
{
    (void)unused;
    /*
     * The BSP stores lr - 4: the instruction itself in ARM state and for
     * 32-bit Thumb instructions; a 16-bit Thumb instruction is 2 bytes later.
     */
    fault(PANIC_UNDEFINED_INSTRUCTION, UndefinedExceptionAddr, 0U, 0U);
}

static void on_prefetch_abort(void *unused)
{
    (void)unused;
    fault(PANIC_PREFETCH_ABORT, PrefetchAbortAddr,
          READ_CP15(c5, 1, c0) /* IFSR */, READ_CP15(c6, 2, c0) /* IFAR */);
}

static void on_data_abort(void *unused)
{
    uint32_t dfsr = READ_CP15(c5, 0, c0);
    uint32_t dfar = READ_CP15(c6, 0, c0);
    uintptr_t bottom = (uintptr_t)_stack_end;

    (void)unused;

    /* An abort the application expects and handles: resume where it says,
     * instead of panicking (panic_set_data_abort_fixup()) */
    uintptr_t resume = data_abort_fixup ? data_abort_fixup(DataAbortAddr, dfar) : 0U;

    if (resume != 0U) {
        /* DataAbortHandler returns to its saved lr - 8, at the top of the
         * Abort stack */
        volatile uint32_t *saved_lr = (volatile uint32_t *)((uintptr_t)__abort_stack - 4U);

        *saved_lr = resume + 8U;
        return;
    }

    fault(dfar < bottom && dfar >= bottom - STACK_OVERFLOW_ZONE ? PANIC_STACK_OVERFLOW
                                                               : PANIC_DATA_ABORT,
          DataAbortAddr, dfsr, dfar);
}

void panic_set_data_abort_fixup(data_abort_fixup_t fixup)
{
    data_abort_fixup = fixup;
}

static void on_unexpected(void *unused)
{
    (void)unused;
    fault(PANIC_UNEXPECTED_EXCEPTION, 0U, 0U, 0U);
}

/* ---- C and C++ runtime hooks ------------------------------------------------ */

/* exit() and _exit(): the firmware has nowhere to exit to */
__attribute__((noreturn)) void panic_exit(int status, uintptr_t caller)
{
    static struct line detail;

    detail.len = 0;
    put(&detail, "exit status ");
    put_dec(&detail, status);
    detail.buf[detail.len < sizeof(detail.buf) ? detail.len : sizeof(detail.buf) - 1] = '\0';
    panic_from(PANIC_EXIT, caller, detail.buf);
}

/* newlib's assert() */
__attribute__((noreturn)) void __assert_func(const char *file, int line, const char *func,
                                             const char *expr)
{
    static struct line detail;

    detail.len = 0;
    put(&detail, file);
    put(&detail, ":");
    put_dec(&detail, line);
    put(&detail, " ");
    put(&detail, func ? func : "?");
    put(&detail, "(): ");
    put(&detail, expr);
    detail.buf[detail.len < sizeof(detail.buf) ? detail.len : sizeof(detail.buf) - 1] = '\0';
    panic_from(PANIC_ASSERT, (uintptr_t)__builtin_return_address(0), detail.buf);
}

/* A pure virtual function was called (an object used during construction or
 * after destruction) */
__attribute__((noreturn)) void __cxa_pure_virtual(void)
{
    panic_from(PANIC_PURE_VIRTUAL, (uintptr_t)__builtin_return_address(0), NULL);
}

/* ---- set up, before main() -------------------------------------------------- */

__attribute__((constructor)) static void panic_init(void)
{
    crash.magic = 0U;

    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_UNDEFINED_INT, on_undefined, NULL);
    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_PREFETCH_ABORT_INT, on_prefetch_abort, NULL);
    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_DATA_ABORT_INT, on_data_abort, NULL);
    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_SWI_INT, on_unexpected, NULL);
    Xil_ExceptionRegisterHandler(XIL_EXCEPTION_ID_FIQ_INT, on_unexpected, NULL);
}
