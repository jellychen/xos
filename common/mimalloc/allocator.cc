/**
 * @file allocator.cc
 * @brief Forwards the module's allocation and diagnostics API to Microsoft mimalloc.
 */

#include "allocator.h"

#include <bit>
#include <cstdlib>

#include <mimalloc.h>

namespace XOS::Common::Mimalloc {

/**
 * @brief Allocates an uninitialized block through the default heap.
 * @param size Requested size in bytes.
 * @return The owned block, or nullptr on failure.
 */
void* Allocate(std::size_t size) noexcept {
    return mi_malloc(size);
}

/**
 * @brief Lets mimalloc check the array size before allocating uninitialized storage.
 * @param count Number of elements.
 * @param elementSize Size of an element in bytes.
 * @return The owned block, or nullptr on overflow or allocation failure.
 */
void* AllocateArray(std::size_t count, std::size_t elementSize) noexcept {
    return mi_mallocn(count, elementSize);
}

/**
 * @brief Lets mimalloc check the array size and initialize the storage to zero.
 * @param count Number of elements.
 * @param elementSize Size of an element in bytes.
 * @return The owned zero-filled block, or nullptr on overflow or allocation failure.
 */
void* AllocateZeroed(std::size_t count, std::size_t elementSize) noexcept {
    return mi_calloc(count, elementSize);
}

/**
 * @brief Allocates aligned storage through the default heap.
 * @param size Requested size in bytes.
 * @param alignment A nonzero power of two in bytes.
 * @return The owned aligned block, or nullptr on invalid alignment or failure.
 */
void* AllocateAligned(std::size_t size, std::size_t alignment) noexcept {
    // Reject invalid inputs before reaching upstream alignment assertions.
    if (!std::has_single_bit(alignment)) {
        return nullptr;
    }
    return mi_malloc_aligned(size, alignment);
}

/**
 * @brief Allocates zero-filled aligned storage through the default heap.
 * @param count Number of elements.
 * @param elementSize Size of an element in bytes.
 * @param alignment A nonzero power of two in bytes.
 * @return The owned aligned block, or nullptr on invalid alignment or failure.
 */
void* AllocateZeroedAligned(
    std::size_t count,
    std::size_t elementSize,
    std::size_t alignment) noexcept {
    // Keep invalid alignment recoverable in every upstream build mode.
    if (!std::has_single_bit(alignment)) {
        return nullptr;
    }
    return mi_calloc_aligned(count, elementSize, alignment);
}

/**
 * @brief Delegates byte resizing and ownership transfer to mimalloc.
 * @param block A live mimalloc block or nullptr.
 * @param size New size in bytes.
 * @return The owned resized block, or nullptr with block still valid on failure.
 */
void* Reallocate(void* block, std::size_t size) noexcept {
    return mi_realloc(block, size);
}

/**
 * @brief Delegates checked array resizing to mimalloc.
 * @param block A live mimalloc block or nullptr.
 * @param count New number of elements.
 * @param elementSize Size of an element in bytes.
 * @return The owned resized block, or nullptr with block still valid on failure.
 */
void* ReallocateArray(void* block, std::size_t count, std::size_t elementSize) noexcept {
    return mi_reallocn(block, count, elementSize);
}

/**
 * @brief Delegates aligned byte resizing to mimalloc.
 * @param block A live mimalloc block or nullptr.
 * @param size New size in bytes.
 * @param alignment A nonzero power of two in bytes.
 * @return The owned resized block, or nullptr with block still valid on failure.
 */
void* ReallocateAligned(void* block, std::size_t size, std::size_t alignment) noexcept {
    // An invalid alignment must leave the caller's existing allocation intact.
    if (!std::has_single_bit(alignment)) {
        return nullptr;
    }
    return mi_realloc_aligned(block, size, alignment);
}

/**
 * @brief Lets mimalloc release a block across heap and thread boundaries.
 * @param block A live mimalloc block or nullptr.
 */
void Deallocate(void* block) noexcept {
    mi_free(block);
}

/**
 * @brief Reads the upstream usable size for a block.
 * @param block A live mimalloc block or nullptr.
 * @return Usable bytes, or zero for nullptr.
 */
std::size_t UsableSize(const void* block) noexcept {
    return mi_usable_size(block);
}

/**
 * @brief Queries the size class through mimalloc.
 * @param size Requested size in bytes.
 * @return The corresponding size class in bytes.
 */
std::size_t GoodSize(std::size_t size) noexcept {
    return mi_good_size(size);
}

/**
 * @brief Checks page membership through the upstream address map.
 * @param address Any address, including nullptr.
 * @return True when mimalloc manages the page containing address.
 */
bool IsHeapAddress(const void* address) noexcept {
    return mi_any_heap_contains(address);
}

/**
 * @brief Checks a standard allocation against mimalloc's address map.
 * @return True when a standard allocation succeeds and belongs to mimalloc.
 */
bool UsesMimallocForMalloc() noexcept {
    // Release the probe through the same runtime entry point that supplied it.
    void* const block = std::malloc(1);
    const bool  owned = mi_any_heap_contains(block);
    std::free(block);
    return owned;
}

/**
 * @brief Invokes collection on the calling thread's default heap.
 * @param force Whether to perform eager collection.
 */
void Collect(bool force) noexcept {
    mi_collect(force);
}

/**
 * @brief Queries the upstream library linked into the process.
 * @return Mimalloc's numeric version.
 */
int Version() noexcept {
    return mi_version();
}

/**
 * @brief Forwards a synchronous statistics request to mimalloc.
 * @param writer Optional output callback.
 * @param context Optional user data borrowed during the call.
 */
void PrintStatistics(StatisticsWriter writer, void* context) noexcept {
    mi_stats_print_out(writer, context);
}

}  // namespace XOS::Common::Mimalloc
