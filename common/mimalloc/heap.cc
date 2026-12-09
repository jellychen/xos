/**
 * @file heap.cc
 * @brief Manages the lifetime and allocation operations of an upstream heap handle.
 */

#include "heap.h"

#include <bit>
#include <exception>
#include <new>

#include <mimalloc.h>

namespace XOS::Common::Mimalloc {

/**
 * @brief Acquires the upstream heap handle.
 * @throws std::bad_alloc If the upstream allocator cannot create a heap.
 */
Heap::Heap() : heap_(mi_heap_new()) {
    if (heap_ == nullptr) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::bad_alloc();
#else
        std::terminate();
#endif
    }
}

/**
 * @brief Releases the upstream heap handle while preserving live blocks.
 */
Heap::~Heap() noexcept {
    mi_heap_delete(static_cast<mi_heap_t*>(heap_));
}

/**
 * @brief Allocates uninitialized bytes from the owned heap.
 * @param size Requested size in bytes.
 * @return The owned block, or nullptr on failure.
 */
void* Heap::Allocate(std::size_t size) const noexcept {
    return mi_heap_malloc(static_cast<mi_heap_t*>(heap_), size);
}

/**
 * @brief Delegates checked multiplication and zero initialization to the owned heap.
 * @param count Number of elements.
 * @param elementSize Size of each element in bytes.
 * @return The owned block, or nullptr on overflow or allocation failure.
 */
void* Heap::AllocateZeroed(std::size_t count, std::size_t elementSize) const noexcept {
    return mi_heap_calloc(static_cast<mi_heap_t*>(heap_), count, elementSize);
}

/**
 * @brief Allocates aligned bytes from the owned heap.
 * @param size Requested size in bytes.
 * @param alignment A nonzero power of two in bytes.
 * @return The owned aligned block, or nullptr on invalid alignment or failure.
 */
void* Heap::AllocateAligned(std::size_t size, std::size_t alignment) const noexcept {
    // Keep invalid alignment recoverable in every upstream build mode.
    if (!std::has_single_bit(alignment)) {
        return nullptr;
    }
    return mi_heap_malloc_aligned(static_cast<mi_heap_t*>(heap_), size, alignment);
}

/**
 * @brief Queries upstream page membership against the owned heap.
 * @param address Any address, including nullptr.
 * @return True for an address in the heap.
 */
bool Heap::ContainsAddress(const void* address) const noexcept {
    return mi_heap_contains(static_cast<mi_heap_t*>(heap_), address);
}

/**
 * @brief Relinquishes the current thread's ability to allocate from this heap.
 */
void Heap::ReleaseCurrentThread() const noexcept {
    mi_thread_heap_release(static_cast<mi_heap_t*>(heap_));
}

}  // namespace XOS::Common::Mimalloc
