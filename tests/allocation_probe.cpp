#include "allocation_probe.h"
#include <cstdlib>
#include <new>

namespace {
thread_local bool observing = false;
thread_local std::uint64_t allocations = 0;
} // namespace

// Test-only replacement allocation ABI. Payload allocation is checked separately
// by a failing memory policy; this probe observes ordinary metadata allocations.
void *operator new(std::size_t size) {
    if (observing) {
        ++allocations;
    }
    if (void *result = std::malloc(size == 0 ? 1 : size)) {
        return result;
    }
    throw std::bad_alloc();
}

void *operator new[](std::size_t size) {
    return ::operator new(size);
}

void *operator new(std::size_t size, const std::nothrow_t &) noexcept {
    try {
        return ::operator new(size);
    } catch (...) {
        return nullptr;
    }
}

void *operator new[](std::size_t size, const std::nothrow_t &tag) noexcept {
    return ::operator new(size, tag);
}

void operator delete(void *pointer) noexcept {
    std::free(pointer);
}

void operator delete[](void *pointer) noexcept {
    std::free(pointer);
}

void operator delete(void *pointer, std::size_t) noexcept {
    std::free(pointer);
}

void operator delete[](void *pointer, std::size_t) noexcept {
    std::free(pointer);
}

void operator delete(void *pointer, const std::nothrow_t &) noexcept {
    std::free(pointer);
}

void operator delete[](void *pointer, const std::nothrow_t &) noexcept {
    std::free(pointer);
}

void begin_allocation_probe() noexcept {
    allocations = 0;
    observing = true;
}

gyldan::testing::AttemptCount end_allocation_probe() noexcept {
    observing = false;
    return gyldan::testing::AttemptCount::of(allocations);
}
