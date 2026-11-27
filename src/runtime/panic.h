/*
 * panic.h - what happens when the firmware cannot go on
 *
 * Every fatal error ends in panic(): CPU exceptions (undefined instruction,
 * prefetch and data aborts, and the never expected SVC and FIQ), a System
 * stack overflow (a data abort in the unmapped memory just below it),
 * abort(), exit(), a failed assert() and a pure virtual call. panic():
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
};

/*
 * The crash record: the last 44..12 bytes of BTCM, just below the shared
 * memory mailbox. R5 address 0x2FFD4; Linux reads it at 0xFFE2FFD4 (R5_0)
 * or 0xFFEBFFD4 (R5_1) while the core is powered.
 *
 * Cleared at boot; `magic` is written last, so a record with the magic is
 * complete.
 */
#define CRASH_RECORD_MAGIC  0x48535243U     /* "CRSH" */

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

/* exit()/_exit(): PANIC_EXIT, with the exit status in the report */
__attribute__((noreturn)) void panic_exit(int status, uintptr_t caller);

#ifdef __cplusplus
}
#endif

#endif /* PANIC_H */
