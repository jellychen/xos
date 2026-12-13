/**
 * @file pp-pool-alloc.h
 * @brief Allocates page-backed storage with stack-like lifetime scopes.
 */

#ifndef TSCC_PP_POOL_ALLOC_H
#define TSCC_PP_POOL_ALLOC_H

#ifndef NDEBUG

/**
 * @brief Enables per-allocation guard regions and debug pool tracking.
 */
#define GUARD_BLOCKS
#endif

#include "pp-visibility.h"

#include <cstddef>
#include <cstring>
#include <vector>

namespace XOS::TSCC::PP {

/**
 * @brief Allocates page-backed storage with stack-like lifetime scopes.
 */
class TPoolAllocator {
public:

    /**
     * @brief Creates an empty page pool with the requested growth and alignment settings.
     *
     * @param growthIncrement Requested pool page size in bytes; values below 4096 are raised to
     * 4096.
     * @param allocationAlignment Requested payload alignment in bytes; normalized upward to a power
     * of two no smaller than pointer alignment.
     */
    TPoolAllocator(int growthIncrement = 8 * 1024, int allocationAlignment = 16);

    /**
     * @brief Checks tracked allocations and releases all owned pool pages.
     */
    ~TPoolAllocator();

    /**
     * @brief Saves the pool position and starts a new allocation scope.
     */
    void Push();

    /**
     * @brief Restores the last saved pool position and reclaims allocations made since that save.
     */
    void Pop();

    /**
     * @brief Restores all saved pool positions.
     */
    void PopAll();

    /**
     * @brief Releases unused cached pages above a bounded retention limit.
     * @param maximumPages Maximum ordinary pages to retain; active allocations are never touched.
     */
    void ReleaseUnusedPages(size_t maximumPages);

    /**
     * @brief Allocates aligned payload storage and grows the pool when necessary.
     *
     * @param numBytes Requested payload byte count, excluding debug tracking and guard regions.
     * @return Pool-owned storage, or null if the underlying pool allocation fails; individual
     * blocks must not be freed.
     */
    TSCC_EXPORT_FOR_TESTS
    void* Allocate(size_t numBytes);

protected:

    struct THeader;

    struct TAllocState;

    /**
     * @brief Saved allocation states restored in last-in, first-out order.
     */
    typedef std::vector<TAllocState> TAllocStack;

    /**
     * @brief Initializes optional debug tracking and returns the user payload address.
     *
     * @param block Owning pool-page header used to link debug allocation records.
     * @param memory Non-null raw allocation address within the owning pool page.
     * @param numBytes Requested payload byte count, excluding debug tracking and guard regions.
     * @return Borrowed payload address valid until its pool scope is reclaimed.
     */
    void* InitializeAllocation(THeader* block, unsigned char* memory, size_t numBytes);

    /**
     * @brief Pool page size in bytes after constructor normalization.
     */
    size_t page_size_;

    /**
     * @brief Normalized power-of-two allocation alignment in bytes.
     */
    size_t alignment_;

    /**
     * @brief Alignment mask equal to alignment_ minus one.
     */
    size_t alignment_mask_;

    /**
     * @brief Aligned byte offset between a pool page header and its first allocation.
     */
    size_t header_skip_;

    /**
     * @brief Byte offset of the next allocation within the active page.
     */
    size_t current_page_offset_;

    /**
     * @brief Reusable pool pages retained for later allocations; null when none are available.
     */
    THeader* free_list_;

    /**
     * @brief Chain of active pool pages; null before the first allocation.
     */
    THeader* in_use_list_;

    /**
     * @brief Saved page-and-offset states for nested pool lifetime scopes.
     */
    TAllocStack stack_;

    /**
     * @brief Number of ordinary pages currently available in free_list_.
     */
    size_t cached_pages_ = 0;

    /**
     * @brief Cumulative number of allocation calls.
     */
    size_t num_calls_;

    /**
     * @brief Cumulative requested payload size in bytes.
     */
    size_t total_bytes_;

private:

    /**
     * @brief Disables assignment through an inaccessible declaration with no implementation.
     *
     * @param other Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     * @return Reference to the assigned object; this inaccessible declaration has no definition.
     */
    TPoolAllocator& operator=(const TPoolAllocator& other);

    /**
     * @brief Disables copying of this object by retaining an inaccessible copy declaration.
     *
     * @param other Borrowed pool or allocator whose backing pool is shared; it must outlive this
     * adapter and its allocations.
     */
    TPoolAllocator(const TPoolAllocator& other);
};

/**
 * @brief Returns the active allocator, falling back to the current thread default.
 *
 * @return Borrowed reference to the active allocator for the current thread.
 */
TSCC_EXPORT_FOR_TESTS
extern TPoolAllocator& GetThreadPoolAllocator();

/**
 * @brief Selects the allocator used by subsequent pooled allocations on this thread.
 *
 * @param poolAllocator Pool selected for this thread; null restores use of the default thread pool.
 * @return Previously selected pointer, including null when no pool was selected.
 */
TPoolAllocator* SetThreadPoolAllocator(TPoolAllocator* poolAllocator) noexcept;

}  // namespace XOS::TSCC::PP

#endif
