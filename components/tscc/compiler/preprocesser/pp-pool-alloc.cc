/**
 * @file pp-pool-alloc.cc
 * @brief Thread-local page pools, scope restoration and debug allocation checking.
 */

#include "pp-strings.h"

#include "pp-pool-alloc.h"
#include "pp-allocation.h"
#include "pp-common.h"
#include "pp-pool-page.h"
#include "pp-pool-state.h"

#ifdef DISABLE_THREAD_SUPPORT

/**
 * @brief Marks per-thread allocator state; empty only when thread support is disabled.
 */
#define THREAD_LOCAL
#else

/**
 * @brief Marks per-thread allocator state; empty only when thread support is disabled.
 */
#define THREAD_LOCAL thread_local
#endif

namespace XOS::TSCC::PP {

namespace {
/**
 * @brief Borrowed active pool for this thread; null selects its default allocator.
 */
THREAD_LOCAL TPoolAllocator* threadPoolAllocator = nullptr;

/**
 * @brief Returns the fallback allocator owned by the current thread.
 *
 * @return Non-null borrowed pointer to the allocator owned by the current thread.
 */
TPoolAllocator* GetDefaultThreadPoolAllocator() {
    THREAD_LOCAL TPoolAllocator defaultAllocator;
    return &defaultAllocator;
}
}  // namespace

/**
 * @brief Returns the active allocator, falling back to the current thread default.
 *
 * @return Borrowed reference to the active allocator for the current thread.
 */
TPoolAllocator& GetThreadPoolAllocator() {
    return *(threadPoolAllocator ? threadPoolAllocator : GetDefaultThreadPoolAllocator());
}

/**
 * @brief Selects the allocator used by subsequent pooled allocations on this thread.
 *
 * @param poolAllocator Pool selected for this thread; null restores use of the default thread pool.
 * @return Previously selected pointer without creating the default allocator.
 */
TPoolAllocator* SetThreadPoolAllocator(TPoolAllocator* poolAllocator) noexcept {
    auto* previous      = threadPoolAllocator;
    threadPoolAllocator = poolAllocator;
    return previous;
}

/**
 * @brief Creates an empty page pool with the requested growth and alignment settings.
 *
 * @param growthIncrement Requested pool page size in bytes; values below 4096 are raised to 4096.
 * @param allocationAlignment Requested payload alignment in bytes; normalized to a pointer-size
 * multiple and then a power of two no smaller than pointer alignment.
 */
TPoolAllocator::TPoolAllocator(int growthIncrement, int allocationAlignment)
    : page_size_(growthIncrement),
      alignment_(allocationAlignment),
      free_list_(nullptr),
      in_use_list_(nullptr),
      num_calls_(0),
      total_bytes_(0) {
    if (page_size_ < 4 * 1024) {
        page_size_ = 4 * 1024;
    }

    current_page_offset_ = page_size_;

    size_t minAlign = sizeof(void*);
    alignment_ &= ~(minAlign - 1);
    if (alignment_ < minAlign) {
        alignment_ = minAlign;
    }
    size_t a = 1;
    while (a < alignment_) {
        a <<= 1;
    }
    alignment_      = a;
    alignment_mask_ = a - 1;

    header_skip_ = minAlign;
    if (header_skip_ < sizeof(THeader)) {
        header_skip_ = (sizeof(THeader) + alignment_mask_) & ~alignment_mask_;
    }

    Push();
}

/**
 * @brief Checks tracked allocations and releases all owned pool pages.
 */
TPoolAllocator::~TPoolAllocator() {
    while (in_use_list_) {
        THeader* next = in_use_list_->next_page_;
        in_use_list_->~THeader();
        delete[] reinterpret_cast<char*>(in_use_list_);
        in_use_list_ = next;
    }

    while (free_list_) {
        THeader* next = free_list_->next_page_;
        delete[] reinterpret_cast<char*>(free_list_);
        free_list_ = next;
    }
}

#ifdef GUARD_BLOCKS

/**
 * @brief Verifies one allocation guard region in debug builds.
 *
 * @param blockMem Non-null start of the guard bytes being checked.
 * @param val Expected byte pattern for every byte of the checked guard region.
 * @param locText Borrowed diagnostic label identifying the guard before or after the payload.
 */
void TAllocation::CheckGuardBlock(unsigned char* blockMem, unsigned char val, const char* locText)
    const
#else

/**
 * @brief Verifies one allocation guard region in debug builds.
 *
 * @param blockMem Non-null start of the guard bytes being checked.
 * @param val Expected byte pattern for every byte of the checked guard region.
 * @param locText Borrowed diagnostic label identifying the guard before or after the payload.
 */
void TAllocation::CheckGuardBlock(unsigned char* blockMem, unsigned char val, const char* locText)
    const
#endif
{
#ifdef GUARD_BLOCKS
    for (size_t x = 0; x < guard_block_size_; x++) {
        if (blockMem[x] != val) {
            const int maxSize = 80;
            char      assertMsg[maxSize];

            snprintf(
                assertMsg,
                maxSize,
                Text::kPoolallocDamageSZuByteAllocationAt0x,
                locText,
                size_,
                Data());
            fputs(assertMsg, stderr);
            assert(false);
        }
    }
#else
    assert(guardBlockSize == 0);
#endif
}

/**
 * @brief Saves the pool position and starts a new allocation scope.
 */
void TPoolAllocator::Push() {
    TAllocState state = {current_page_offset_, in_use_list_};

    stack_.push_back(state);

    current_page_offset_ = page_size_;
}

/**
 * @brief Restores the last saved pool position and reclaims allocations made since that save.
 */
void TPoolAllocator::Pop() {
    if (stack_.size() < 1) {
        return;
    }

    THeader* page        = stack_.back().page_;
    current_page_offset_ = stack_.back().offset_;

    while (in_use_list_ != page) {
        THeader* nextInUse = in_use_list_->next_page_;
        size_t   pageCount = in_use_list_->page_count_;

        in_use_list_->~THeader();

        if (pageCount > 1) {
            delete[] reinterpret_cast<char*>(in_use_list_);
        } else {
            in_use_list_->next_page_ = free_list_;
            free_list_               = in_use_list_;
            ++cached_pages_;
        }
        in_use_list_ = nextInUse;
    }

    stack_.pop_back();
}

/**
 * @brief Trims inactive cached pages without invalidating any active allocation scope.
 * @param maximumPages Maximum ordinary pages retained for reuse by later requests.
 */
void TPoolAllocator::ReleaseUnusedPages(size_t maximumPages) {
    while (cached_pages_ > maximumPages && free_list_) {
        THeader* page = free_list_;
        free_list_    = page->next_page_;
        delete[] reinterpret_cast<char*>(page);
        --cached_pages_;
    }
}

/**
 * @brief Restores all saved pool positions.
 */
void TPoolAllocator::PopAll() {
    while (stack_.size() > 0) {
        Pop();
    }
}

/**
 * @brief Initializes optional debug tracking and returns the user payload address.
 *
 * @param block Owning pool-page header used to link debug allocation records.
 * @param memory Non-null raw allocation address within the owning pool page.
 * @param numBytes Requested payload byte count, excluding debug tracking and guard regions.
 * @return Borrowed payload address valid until its pool scope is reclaimed.
 */
void* TPoolAllocator::InitializeAllocation(THeader* block, unsigned char* memory, size_t numBytes) {
#ifdef GUARD_BLOCKS
    new (memory) TAllocation(numBytes, memory, block->last_allocation_);
    block->last_allocation_ = reinterpret_cast<TAllocation*>(memory);
#else
    (void)block;
    (void)numBytes;
#endif
    return TAllocation::OffsetAllocation(memory);
}

/**
 * @brief Allocates aligned payload storage and grows the pool when necessary.
 *
 * @param numBytes Requested payload byte count, excluding debug tracking and guard regions.
 * @return Pool-owned storage, or null if the underlying pool allocation fails; individual blocks
 * must not be freed.
 */
void* TPoolAllocator::Allocate(size_t numBytes) {
    size_t allocationSize = TAllocation::AllocationSize(numBytes);

    ++num_calls_;
    total_bytes_ += numBytes;

    if (current_page_offset_ + allocationSize <= page_size_) {
        unsigned char* memory =
            reinterpret_cast<unsigned char*>(in_use_list_) + current_page_offset_;
        current_page_offset_ += allocationSize;
        current_page_offset_ = (current_page_offset_ + alignment_mask_) & ~alignment_mask_;

        return InitializeAllocation(in_use_list_, memory, numBytes);
    }

    if (allocationSize + header_skip_ > page_size_) {
        size_t   numBytesToAlloc = allocationSize + header_skip_;
        THeader* memory          = reinterpret_cast<THeader*>(::new char[numBytesToAlloc]);
        if (memory == nullptr) {
            return nullptr;
        }

        new (memory) THeader(in_use_list_, (numBytesToAlloc + page_size_ - 1) / page_size_);
        in_use_list_ = memory;

        current_page_offset_ = page_size_;

        return reinterpret_cast<void*>(reinterpret_cast<UINT_PTR>(memory) + header_skip_);
    }

    THeader* memory;
    if (free_list_) {
        memory     = free_list_;
        free_list_ = free_list_->next_page_;
        --cached_pages_;
    } else {
        memory = reinterpret_cast<THeader*>(::new char[page_size_]);
        if (memory == nullptr) {
            return nullptr;
        }
    }

    new (memory) THeader(in_use_list_, 1);
    in_use_list_ = memory;

    unsigned char* ret   = reinterpret_cast<unsigned char*>(in_use_list_) + header_skip_;
    current_page_offset_ = (header_skip_ + allocationSize + alignment_mask_) & ~alignment_mask_;

    return InitializeAllocation(in_use_list_, ret, numBytes);
}

/**
 * @brief Checks this allocation and all preceding allocations in its page.
 */
void TAllocation::CheckAllocList() const {
    for (const TAllocation* alloc = this; alloc != nullptr; alloc = alloc->prev_alloc_) {
        alloc->Check();
    }
}

}  // namespace XOS::TSCC::PP
