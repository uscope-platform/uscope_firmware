/*
 * no_alloc.c - the firmware does not allocate memory at run time
 *
 * Three layers, all set up here and in no_alloc_new.cpp and CMakeLists.txt:
 *
 *  1. Firmware code that calls malloc(), calloc(), realloc(), memalign(),
 *     aligned_alloc(), posix_memalign() or any operator new does not link:
 *     the link wraps those symbols (-Wl,--wrap=...) to __wrap_* symbols that
 *     do not exist, and the error names the function that made the call.
 *
 *  2. newlib allocates internally through the reentrant _malloc_r family
 *     (stdio buffers, number formatting). Those are defined here to fail:
 *     they return NULL with errno = ENOMEM, and newlib's allocator is never
 *     linked. stdio copes by running unbuffered.
 *
 *  3. There is no heap: _sbrk always fails, and the linker scripts have no
 *     .heap section.
 *
 * free(), _free_r() and operator delete are no-ops: nothing can have been
 * allocated, but library code and deleting destructors still refer to them.
 */

#include <errno.h>
#include <stddef.h>
#include <reent.h>

/* ---- newlib's internal allocator: always out of memory ---------------- */

void *_malloc_r(struct _reent *r, size_t size)
{
    (void)size;
    _REENT_ERRNO(r) = ENOMEM;
    return NULL;
}

void *_calloc_r(struct _reent *r, size_t n, size_t size)
{
    (void)n;
    (void)size;
    _REENT_ERRNO(r) = ENOMEM;
    return NULL;
}

void *_realloc_r(struct _reent *r, void *ptr, size_t size)
{
    (void)ptr;
    (void)size;
    _REENT_ERRNO(r) = ENOMEM;
    return NULL;
}

void *_memalign_r(struct _reent *r, size_t align, size_t size)
{
    (void)align;
    (void)size;
    _REENT_ERRNO(r) = ENOMEM;
    return NULL;
}

void _free_r(struct _reent *r, void *ptr)
{
    (void)r;
    (void)ptr;
}

void free(void *ptr)
{
    (void)ptr;
}

/* ---- no heap ------------------------------------------------------------ */

void *_sbrk(ptrdiff_t increment)
{
    (void)increment;
    errno = ENOMEM;
    return (void *)-1;
}
