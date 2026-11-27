/*
 * stdio.c - the standard formatted output functions, without newlib's stdio
 *
 * newlib's printf family is one large formatter on top of its FILE layer
 * (about 24 KB here), and its floating-point conversions need the allocator,
 * which the firmware does not have. These definitions replace it with the
 * vendored printf (third_party/printf), which formats into a callback and
 * never allocates:
 *
 *   printf, vprintf, puts, putchar          -> stdout -> the log area
 *   fprintf, vfprintf, fputs, fputc, fwrite -> stdout or stderr -> the log
 *   sprintf, snprintf, vsprintf, vsnprintf  -> a caller's buffer
 *
 * puts, putchar, fputs, fputc and fwrite are here because GCC rewrites some
 * calls into them: printf("text\n") becomes puts("text"), printf("%c", c)
 * putchar(c), fprintf(f, "text") fputs or fwrite. Without them newlib's stdio
 * would come back through the rewritten calls.
 *
 * Output to stdout and stderr goes to shm_log_write() in chunks of up to
 * LOG_CHUNK bytes, at least once per call, so each call reaches the log as
 * soon as it returns. Other streams do not exist: EBADF.
 *
 * Same rule as the log: call from the background only, not from interrupt
 * handlers.
 */

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <printf/printf.h>

#include "shm.h"

#define LOG_CHUNK   64

struct log_buffer {
    char data[LOG_CHUNK];
    size_t len;
};

static void log_flush(struct log_buffer *b)
{
    if (b->len) {
        shm_log_write(b->data, b->len);
        b->len = 0;
    }
}

/* vfctprintf() output callback */
static void log_putc(char c, void *arg)
{
    struct log_buffer *b = arg;

    b->data[b->len++] = c;
    if (b->len == LOG_CHUNK)
        log_flush(b);
}

static int log_vprintf(const char *format, va_list ap)
{
    struct log_buffer b = { .len = 0 };
    int n = vfctprintf(log_putc, &b, format, ap);

    log_flush(&b);
    return n;
}

static int is_log_stream(FILE *f)
{
    if (f == stdout || f == stderr)
        return 1;
    errno = EBADF;
    return 0;
}

/* Used by printf_() and vprintf_(), which nothing here calls, but defined so
 * that the library links in any case */
void putchar_(char c)
{
    shm_log_write(&c, 1);
}

/* ---- stdout ------------------------------------------------------------- */

int vprintf(const char *format, va_list ap)
{
    return log_vprintf(format, ap);
}

int printf(const char *format, ...)
{
    va_list ap;
    int n;

    va_start(ap, format);
    n = log_vprintf(format, ap);
    va_end(ap);
    return n;
}

int puts(const char *s)
{
    size_t len = strlen(s);

    shm_log_write(s, len);
    shm_log_write("\n", 1);
    return (int)len + 1;
}

int putchar(int c)
{
    char ch = (char)c;

    shm_log_write(&ch, 1);
    return (unsigned char)ch;
}

/* ---- stdout and stderr ----------------------------------------------------- */

int vfprintf(FILE *f, const char *format, va_list ap)
{
    if (!is_log_stream(f))
        return -1;
    return log_vprintf(format, ap);
}

int fprintf(FILE *f, const char *format, ...)
{
    va_list ap;
    int n;

    va_start(ap, format);
    n = vfprintf(f, format, ap);
    va_end(ap);
    return n;
}

/* newlib's integer-only variant, called by assert() in debug builds */
int fiprintf(FILE *f, const char *format, ...)
{
    va_list ap;
    int n;

    va_start(ap, format);
    n = vfprintf(f, format, ap);
    va_end(ap);
    return n;
}

int fputs(const char *s, FILE *f)
{
    if (!is_log_stream(f))
        return EOF;
    shm_log_write(s, strlen(s));
    return 0;
}

int fputc(int c, FILE *f)
{
    char ch = (char)c;

    if (!is_log_stream(f))
        return EOF;
    shm_log_write(&ch, 1);
    return (unsigned char)ch;
}

size_t fwrite(const void *data, size_t size, size_t count, FILE *f)
{
    if (!is_log_stream(f))
        return 0;
    shm_log_write(data, size * count);
    return count;
}

/* ---- buffers ------------------------------------------------------------ */

int vsnprintf(char *s, size_t n, const char *format, va_list ap)
{
    return vsnprintf_(s, n, format, ap);
}

int snprintf(char *s, size_t n, const char *format, ...)
{
    va_list ap;
    int r;

    va_start(ap, format);
    r = vsnprintf_(s, n, format, ap);
    va_end(ap);
    return r;
}

int vsprintf(char *s, const char *format, va_list ap)
{
    return vsprintf_(s, format, ap);
}

int sprintf(char *s, const char *format, ...)
{
    va_list ap;
    int r;

    va_start(ap, format);
    r = vsprintf_(s, format, ap);
    va_end(ap);
    return r;
}
