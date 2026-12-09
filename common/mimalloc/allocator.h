/**
 * @file allocator.h
 * @brief Exposes mimalloc byte allocation, resizing and diagnostics.
 */

#ifndef COMMON_MIMALLOC_ALLOCATOR_H
#define COMMON_MIMALLOC_ALLOCATOR_H

#include <cstddef>

namespace XOS::Common::Mimalloc {

/**
 * @brief Allocates uninitialized bytes from the calling thread's default heap.
 * @param size Requested size in bytes. Zero requests a freeable minimum-size block.
 * @return An owned block to pass to Deallocate, or nullptr if allocation fails.
 */
[[nodiscard]] void* Allocate(std::size_t size) noexcept;

/**
 * @brief Allocates uninitialized storage for an array with checked size multiplication.
 * @param count Number of elements.
 * @param elementSize Size of each element in bytes.
 * @return An owned block to pass to Deallocate, or nullptr on overflow or allocation failure.
 */
[[nodiscard]] void* AllocateArray(std::size_t count, std::size_t elementSize) noexcept;

/**
 * @brief Allocates zero-filled storage with checked size multiplication.
 * @param count Number of elements.
 * @param elementSize Size of each element in bytes.
 * @return An owned block to pass to Deallocate, or nullptr on overflow or allocation failure.
 */
[[nodiscard]] void* AllocateZeroed(std::size_t count, std::size_t elementSize) noexcept;

/**
 * @brief Allocates uninitialized storage with an explicit alignment.
 * @param size Requested size in bytes, which may be any size including zero.
 * @param alignment A nonzero power-of-two alignment in bytes.
 * @return An owned block to pass to Deallocate, or nullptr on invalid alignment or failure.
 */
[[nodiscard]] void* AllocateAligned(std::size_t size, std::size_t alignment) noexcept;

/**
 * @brief Allocates zero-filled aligned storage with checked size multiplication.
 * @param count Number of elements.
 * @param elementSize Size of each element in bytes.
 * @param alignment A nonzero power-of-two alignment in bytes.
 * @return An owned block to pass to Deallocate, or nullptr on invalid alignment or failure.
 */
[[nodiscard]] void*
AllocateZeroedAligned(std::size_t count, std::size_t elementSize, std::size_t alignment) noexcept;

/**
 * @brief Resizes a block, preserving bytes up to the smaller of the old and new sizes.
 * @param block A live mimalloc block, or nullptr to allocate. Use ReallocateAligned to preserve
 * explicit alignment.
 * @param size New size in bytes. Zero requests a freeable minimum-size block.
 * @return The owned resized block, or nullptr with block still valid on failure.
 */
[[nodiscard]] void* Reallocate(void* block, std::size_t size) noexcept;

/**
 * @brief Resizes a block to hold an array with checked size multiplication.
 * @param block A live mimalloc block, or nullptr to allocate.
 * @param count New number of elements.
 * @param elementSize Size of each element in bytes.
 * @return The owned resized block, or nullptr with block still valid on failure or overflow.
 * @see Reallocate
 */
[[nodiscard]] void*
ReallocateArray(void* block, std::size_t count, std::size_t elementSize) noexcept;

/**
 * @brief Resizes a block while guaranteeing the requested alignment.
 * @param block A live mimalloc block, or nullptr to allocate.
 * @param size New size in bytes. Zero requests a freeable minimum-size block.
 * @param alignment A nonzero power-of-two alignment in bytes.
 * @return The owned resized block, or nullptr with block still valid on failure.
 */
[[nodiscard]] void*
ReallocateAligned(void* block, std::size_t size, std::size_t alignment) noexcept;

/**
 * @brief Releases a live block from any thread.
 * @param block A live mimalloc block, or nullptr for a no-op.
 */
void Deallocate(void* block) noexcept;

/**
 * @brief Queries the usable capacity of a live block.
 * @param block A live mimalloc block, or nullptr.
 * @return The usable size in bytes, or zero for nullptr.
 */
[[nodiscard]] std::size_t UsableSize(const void* block) noexcept;

/**
 * @brief Estimates the size class of an ordinary allocation.
 * @param size Requested size in bytes.
 * @return The number of bytes in the size class selected by mimalloc.
 */
[[nodiscard]] std::size_t GoodSize(std::size_t size) noexcept;

/**
 * @brief Checks whether an address is in a mimalloc-managed page.
 * @param address Any address, including nullptr.
 * @return True for a managed address. The result does not establish allocation liveness or bounds.
 */
[[nodiscard]] bool IsHeapAddress(const void* address) noexcept;

/**
 * @brief Probes the allocator reached by a standard malloc call from this module.
 * @return True when the probe succeeds and the allocation belongs to mimalloc.
 */
[[nodiscard]] bool UsesMimallocForMalloc() noexcept;

/**
 * @brief Collects unused memory from the calling thread's default heap.
 * @param force Whether to perform eager collection.
 */
void Collect(bool force = false) noexcept;

/**
 * @brief Reads the linked version of mimalloc.
 * @return The version encoded as major times 10000 plus minor times 100 plus patch.
 */
[[nodiscard]] int Version() noexcept;

/**
 * @brief Receives a null-terminated fragment borrowed for the duration of the callback.
 */
using StatisticsWriter = void (*)(const char* text, void* context) noexcept;

/**
 * @brief Writes mimalloc statistics synchronously.
 * @param writer Callback to receive each fragment, or nullptr for mimalloc's default output.
 * @param context Optional user data passed to writer without taking ownership.
 */
void PrintStatistics(StatisticsWriter writer = nullptr, void* context = nullptr) noexcept;

}  // namespace XOS::Common::Mimalloc

#endif  // COMMON_MIMALLOC_ALLOCATOR_H
