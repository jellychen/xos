/**
 * @file heap.h
 * @brief Owns an independent mimalloc heap while keeping live blocks individually freeable.
 */

#ifndef COMMON_MIMALLOC_HEAP_H
#define COMMON_MIMALLOC_HEAP_H

#include <cstddef>

namespace XOS::Common::Mimalloc {

/**
 * @brief Groups allocations under an independent, shareable mimalloc heap.
 * @details Construct a Heap to allocate from it. Synchronize destruction with all users of the
 * heap and its blocks. Live blocks survive destruction and can still be passed to Deallocate.
 */
class Heap final {
public:

    /**
     * @brief Creates an independent heap.
     * @throws std::bad_alloc If mimalloc cannot create the heap.
     * @details Builds with C++ exceptions disabled terminate on allocation failure.
     */
    Heap();

    /**
     * @brief Releases the heap and transfers live blocks to mimalloc's main heap.
     */
    ~Heap() noexcept;

    /**
     * @brief Preserves unique ownership of the heap handle.
     * @param other An existing heap whose handle cannot be copied.
     */
    Heap(const Heap& other) = delete;

    /**
     * @brief Preserves the identity of the heap for its lifetime.
     * @param other An existing heap whose handle cannot be assigned.
     * @return Copy assignment is disabled.
     */
    Heap& operator=(const Heap& other) = delete;

    /**
     * @brief Allocates bytes from this heap.
     * @param size Requested size in bytes.
     * @return An owned block to pass to Deallocate, or nullptr on failure.
     */
    [[nodiscard]] void* Allocate(std::size_t size) const noexcept;

    /**
     * @brief Allocates zero-filled bytes from this heap with checked size multiplication.
     * @param count Number of elements.
     * @param elementSize Size of each element in bytes.
     * @return An owned block to pass to Deallocate, or nullptr on overflow or allocation failure.
     */
    [[nodiscard]] void* AllocateZeroed(std::size_t count, std::size_t elementSize) const noexcept;

    /**
     * @brief Allocates bytes from this heap with an explicit alignment.
     * @param size Requested size in bytes.
     * @param alignment A nonzero power-of-two alignment in bytes.
     * @return An owned block to pass to Deallocate, or nullptr on invalid alignment or failure.
     */
    [[nodiscard]] void* AllocateAligned(std::size_t size, std::size_t alignment) const noexcept;

    /**
     * @brief Checks whether an address is in a page belonging to this heap.
     * @param address Any address, including nullptr.
     * @return True for an address within the heap. The result does not establish allocation
     * liveness.
     */
    [[nodiscard]] bool ContainsAddress(const void* address) const noexcept;

    /**
     * @brief Releases this heap's thread-local resources on a thread done allocating from it.
     * @details That thread can still free blocks, and future allocations from this heap on that
     * thread return nullptr. Call before destroying the heap if the thread will remain alive.
     */
    void ReleaseCurrentThread() const noexcept;

private:

    /**
     * @brief Opaque upstream heap handle owned for the lifetime of this object.
     */
    void* const heap_;
};

}  // namespace XOS::Common::Mimalloc

#endif  // COMMON_MIMALLOC_HEAP_H
