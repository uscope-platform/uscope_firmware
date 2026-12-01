/*
 * panic.h - what happens when the firmware cannot go on
 *
 * Every fatal error ends in panic(): CPU exceptions (undefined instruction,
 * prefetch and data aborts, and the never expected SVC and FIQ), a System
 * stack overflow (a data abort in the unmapped memory just below it),
 * abort(), exit(), a failed assert(), a pure virtual call and an expired
 * watchdog (WDT_ACTION_IRQ). panic():
 *
 *   1. masks IRQ and FIQ;
 *   2. fills the crash record, a fixed 32-byte block in the core's TCM that
 *      Linux can read whether or not there is a shared memory window;
 *   3. writes a readable report to the log area of the window, if any;
 *   4. stops the core: it sleeps in wfi forever.
 *
 * Linux sees the core stop answering doorbells; the crash record and the log
 * say why.
 */

#ifndef PANIC_H
#define PANIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum panic_reason {
    PANIC_NONE = 0,
    PANIC_UNDEFINED_INSTRUCTION = 1,
    PANIC_PREFETCH_ABORT = 2,       /* fetching an instruction failed */
    PANIC_DATA_ABORT = 3,           /* a load or store failed */
    PANIC_STACK_OVERFLOW = 4,       /* a data abort just below the System stack */
    PANIC_ABORT = 5,                /* abort() */
    PANIC_EXIT = 6,                 /* exit() or _exit(), e.g. main() returned */
    PANIC_ASSERT = 7,               /* a failed assert() */
    PANIC_PURE_VIRTUAL = 8,         /* a pure virtual function was called */
    PANIC_UNEXPECTED_EXCEPTION = 9, /* SVC or FIQ: nothing uses them */
    PANIC_WATCHDOG = 10,            /* the watchdog expired (WDT_ACTION_IRQ) */
};

/*
 * The crash record: the last 32 bytes of BTCM. R5 address 0x2FFE0; Linux
 * reads it at 0xFFE2FFE0 (R5_0) or 0xFFEBFFE0 (R5_1) while the core is
 * powered.
 *
 * Cleared at boot; `magic` is written last, so a record with the magic is
 * complete.
 */
#define CRASH_RECORD_MAGIC  0x48535243U     /* "CRSH" */

/* R5_1's crash record, as R5_0 and Linux see it */
#define CRASH_RECORD_R5_1_ADDR  0xFFEBFFE0U

struct crash_record {
    uint32_t magic;     /* CRASH_RECORD_MAGIC once the record is complete */
    uint32_t reason;    /* enum panic_reason */
    uint32_t pc;        /* faulting instruction, or where panic() was called from */
    uint32_t cpsr;      /* status register of the failing context (mode, T bit...) */
    uint32_t lr;        /* link register of the failing context */
    uint32_t sp;        /* stack pointer of the failing context */
    uint32_t fsr;       /* fault status (DFSR/IFSR) for aborts, else 0 */
    uint32_t far;       /* fault address (DFAR/IFAR) for aborts, else 0 */
};

/*
 * Stop the firmware for a reason that is not a CPU exception. `detail` is an
 * optional line of text for the log (NULL for none).
 */
__attribute__((noreturn)) void panic(enum panic_reason reason, const char *detail);

/* The same, recording `caller` as the failing code's address (for runtime
 * hooks like abort(), which report their own caller) */
__attribute__((noreturn)) void panic_from(enum panic_reason reason, uintptr_t caller,
                                          const char *detail);

/*
 * The same, from an IRQ handler: records the interrupted context (pc, cpsr,
 * sp, lr), i.e. where the code that should have prevented the interrupt was,
 * instead of the handler. IRQ handlers only: it reads the return address the
 * IRQ entry saved, at the top of the IRQ stack or, for an IRQ that preempted
 * code run through irq_run_nested(), just below irq_nest_top.
 */
__attribute__((noreturn)) void panic_interrupted(enum panic_reason reason, const char *detail);

/*
 * Data aborts that are not crashes, e.g. reading memory another processor can
 * power off. For every data abort, fixup(pc, far) is asked first: `pc` is the
 * faulting instruction, `far` the address it accessed. It returns where to
 * resume instead (the faulting instruction is not retried), or 0 for a crash
 * as usual. It runs in the data abort handler: it must only compare, not
 * access anything that could abort again. One fixup at a time; NULL removes
 * it.
 */
typedef uintptr_t (*data_abort_fixup_t)(uintptr_t pc, uintptr_t far);

void panic_set_data_abort_fixup(data_abort_fixup_t fixup);

/* exit()/_exit(): PANIC_EXIT, with the exit status in the report */
__attribute__((noreturn)) void panic_exit(int status, uintptr_t caller);

#ifdef __cplusplus
}
#endif

#endif /* PANIC_H */
