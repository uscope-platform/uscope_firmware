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
 * abort() and _exit() stop the core. Defining abort() here keeps newlib's
 * raise() and the _kill/_getpid stubs it needs out of the image.
 *
 * Not here yet: _gettimeofday and _times (time(), clock()) need a time
 * source; until then libnosys's stubs fail them.
 */

#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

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

/* Stop the core: nothing can be done from here. IRQs and FIQs masked. */
__attribute__((noreturn)) void _exit(int status)
{
    (void)status;
    __asm__ volatile("cpsid if" ::: "memory");
    for (;;)
        __asm__ volatile("wfi");
}

__attribute__((noreturn)) void abort(void)
{
    _exit(134);                 /* 128 + SIGABRT, as a shell would report it */
}
