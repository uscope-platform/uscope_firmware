// no_alloc_new.cpp - operator delete without allocation (see no_alloc.c)
//
// Every operator new is wrapped at link time to a symbol that does not
// exist, so code that allocates with new does not link. Placement new is
// unaffected: it is inline in <new> and allocates nothing.
//
// operator delete must still exist: the deleting destructor of a class with
// a virtual destructor refers to it, whether or not anything is ever
// deleted. Without these definitions libstdc++'s would be linked, and with
// them free() and the allocator. Nothing can have been allocated, so they do
// nothing.

#include <cstddef>
#include <new>

void operator delete(void *) noexcept {}
void operator delete[](void *) noexcept {}
void operator delete(void *, std::size_t) noexcept {}
void operator delete[](void *, std::size_t) noexcept {}
void operator delete(void *, std::align_val_t) noexcept {}
void operator delete[](void *, std::align_val_t) noexcept {}
void operator delete(void *, std::size_t, std::align_val_t) noexcept {}
void operator delete[](void *, std::size_t, std::align_val_t) noexcept {}
void operator delete(void *, const std::nothrow_t &) noexcept {}
void operator delete[](void *, const std::nothrow_t &) noexcept {}
void operator delete(void *, std::align_val_t, const std::nothrow_t &) noexcept {}
void operator delete[](void *, std::align_val_t, const std::nothrow_t &) noexcept {}
