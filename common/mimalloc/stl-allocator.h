/**
 * @file stl-allocator.h
 * @brief Adapts mimalloc to standard containers on libraries with or without PMR.
 */

#ifndef COMMON_MIMALLOC_STL_ALLOCATOR_H
#define COMMON_MIMALLOC_STL_ALLOCATOR_H

#include "allocator.h"

#include <cstddef>
#include <exception>
#include <limits>
#include <new>

namespace XOS::Common::Mimalloc {

/**
 * @brief Supplies aligned mimalloc storage to a standard container for elements of type T.
 * @details Allocators share the same underlying allocator and can release each other's blocks.
 * Builds with exceptions disabled terminate on allocation failure.
 */
template <class T>
class Allocator {
public:

    /**
     * @brief Element type required by std::allocator_traits.
     */
    using value_type = T;

    /**
     * @brief Creates a stateless container allocator.
     */
    Allocator() noexcept = default;

    /**
     * @brief Rebinds to this allocator's element type without changing the underlying heap.
     * @param other An allocator for another element type.
     */
    template <class U>
    Allocator(const Allocator<U>& /*other*/) noexcept {
    }

    /**
     * @brief Allocates uninitialized storage for a container's elements.
     * @param count Number of elements to allocate.
     * @return An owned block aligned for T.
     * @throws std::bad_array_new_length If the requested size overflows.
     * @throws std::bad_alloc If mimalloc cannot allocate the requested storage.
     */
    [[nodiscard]] T* allocate(std::size_t count) {
        // Validate multiplication before calling the byte allocation API.
        if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
            throw std::bad_array_new_length();
#else
            std::terminate();
#endif
        }

        // Standard containers require a nonnull result or an exception for a valid request.
        if (void* block = AllocateAligned(count * sizeof(T), alignof(T))) {
            return static_cast<T*>(block);
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::bad_alloc();
#else
        std::terminate();
#endif
    }

    /**
     * @brief Frees storage allocated for a container.
     * @param block A live block returned by this allocator.
     * @param count Original element count. Mimalloc queries its own allocation metadata.
     */
    void deallocate(T* block, std::size_t /*count*/) noexcept {
        Deallocate(block);
    }

    /**
     * @brief Compares allocators for compatible deallocation.
     * @param other Another allocator backed by mimalloc.
     * @return True because both allocators use the same deallocation function.
     */
    template <class U>
    [[nodiscard]] bool operator==(const Allocator<U>& /*other*/) const noexcept {
        return true;
    }
};

}  // namespace XOS::Common::Mimalloc

#endif  // COMMON_MIMALLOC_STL_ALLOCATOR_H
