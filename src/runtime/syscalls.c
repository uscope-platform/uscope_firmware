/*
 * syscalls.c - the system calls newlib needs, for a firmware without files
 *
 * The only streams are stdin, stdout and stderr:
 *   - stdout and stderr go to the log area of the shared memory window,
 *     which Linux reads (shm_log_write());
 *   - stdin is always at end of file: Linux sends data through the shared
 *     memory, not a stream.
 * Everything else answers as for a stream that is not a file.
 *
 * abort(), exit() and _exit() end in panic() (panic.c): the core stops and
 * leaves a crash record and a log report. Defining abort() keeps newlib's
 * raise() and the _kill/_getpid stubs it needs out of the image; defining
 * exit() keeps out newlib's exit-time stdio cleanup.
 *
 * _gettimeofday (time(), gettimeofday()) reads the real time clock Linux
 * keeps, to the second (rtc.h). _times (clock()) is not here: libnosys's
 * stub fails it.
 */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "panic.h"
#include "rtc.h"
#include "shm.h"

int _write(int fd, const void *buf, size_t len)
{
    if (fd != STDOUT_FILENO && fd != STDERR_FILENO) {
        errno = EBADF;
        return -1;
    }
    return (int)shm_log_write(buf, len);
}

int _read(int fd, void *buf, size_t len)
{
    (void)buf;
    (void)len;
    if (fd != STDIN_FILENO) {
        errno = EBADF;
        return -1;
    }
    return 0;                   /* end of file */
}

int _close(int fd)
{
    (void)fd;
    errno = EBADF;
    return -1;
}

off_t _lseek(int fd, off_t offset, int whence)
{
    (void)fd;
    (void)offset;
    (void)whence;
    errno = ESPIPE;             /* streams cannot seek */
    return (off_t)-1;
}

int _fstat(int fd, struct stat *st)
{
    if (fd < 0 || fd > STDERR_FILENO) {
        errno = EBADF;
        return -1;
    }
    st->st_mode = S_IFCHR;      /* a character device, like a terminal */
    return 0;
}

int _isatty(int fd)
{
    if (fd < 0 || fd > STDERR_FILENO) {
        errno = EBADF;
        return 0;
    }
    return 1;
}

/* The firmware has nowhere to exit to: stop, saying who asked */
__attribute__((noreturn)) void _exit(int status)
{
    panic_exit(status, (uintptr_t)__builtin_return_address(0));
}

/* No atexit handlers or stdio to flush: exit() is _exit() */
__attribute__((noreturn)) void exit(int status)
{
    panic_exit(status, (uintptr_t)__builtin_return_address(0));
}

__attribute__((noreturn)) void abort(void)
{
    panic_from(PANIC_ABORT, (uintptr_t)__builtin_return_address(0), NULL);
}

/* Wall-clock time, whole seconds: the RTC has no finer resolution */
int _gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;
    if (tv) {
        tv->tv_sec = (time_t)rtc_seconds();
        tv->tv_usec = 0;
    }
    return 0;
}
