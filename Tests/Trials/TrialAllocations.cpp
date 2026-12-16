// Linked only by RenderTrial. Count C++ allocations on the measuring thread,
// not driver allocations, C malloc calls or work on background threads.
#include <cstddef>
#include <cstdlib>
#include <new>
#ifdef _WIN32
#include <malloc.h>
#endif

namespace trial {
thread_local std::size_t allocations{};
std::size_t allocationCount() noexcept { return allocations; }
}

void* operator new(std::size_t bytes) {
    void* p = std::malloc(bytes ? bytes : 1);
    if (!p) throw std::bad_alloc();
    ++trial::allocations;
    return p;
}
void* operator new[](std::size_t bytes) { return ::operator new(bytes); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }

void* operator new(std::size_t bytes, std::align_val_t alignment) {
    const auto a = static_cast<std::size_t>(alignment);
#ifdef _WIN32
    void* p = _aligned_malloc(bytes ? bytes : 1, a);
#else
    void* p = nullptr;
    // LLVM also calls aligned new with byte or word alignment. POSIX requires
    // at least pointer alignment even when the requested type needs less.
    const auto native = a < sizeof(void*) ? sizeof(void*) : a;
    if (posix_memalign(&p, native, bytes ? bytes : 1) != 0) throw std::bad_alloc();
#endif
    if (!p) throw std::bad_alloc();
    ++trial::allocations;
    return p;
}
void* operator new[](std::size_t bytes, std::align_val_t a) { return ::operator new(bytes, a); }
void operator delete(void* p, std::align_val_t) noexcept {
#ifdef _WIN32
    _aligned_free(p);
#else
    std::free(p);
#endif
}
void operator delete[](void* p, std::align_val_t a) noexcept { ::operator delete(p, a); }
void operator delete(void* p, std::size_t, std::align_val_t a) noexcept { ::operator delete(p, a); }
void operator delete[](void* p, std::size_t, std::align_val_t a) noexcept { ::operator delete(p, a); }
