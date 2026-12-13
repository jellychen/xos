/**
 * @file pp-pool-page.h
 * @brief Links a pool page to the page chain and optional debug allocation records.
 */

#ifndef TSCC_PP_POOL_PAGE_H
#define TSCC_PP_POOL_PAGE_H

#include "pp-allocation.h"
#include "pp-pool-alloc.h"

namespace XOS::TSCC::PP {

/**
 * @brief Links a pool page to the page chain and optional debug allocation records.
 */
struct TPoolAllocator::THeader {
    /**
     * @brief Links this page to its predecessor and initializes debug allocation tracking.
     *
     * @param nextPage Previous page-chain head, or null when this is the first page.
     * @param pageCount Number of pool pages occupied by this block.
     */
    THeader(THeader* nextPage, size_t pageCount)
        :
#ifdef GUARD_BLOCKS
          last_allocation_(nullptr),
#endif
          next_page_(nextPage),
          page_count_(pageCount) {
    }

    /**
     * @brief Verifies this page allocation records before its storage is reclaimed.
     */
    ~THeader() {
#ifdef GUARD_BLOCKS
        if (last_allocation_) {
            last_allocation_->CheckAllocList();
        }
#endif
    }

#ifdef GUARD_BLOCKS

    /**
     * @brief Most recent tracked allocation in this page, or null when no allocation is recorded.
     */
    TAllocation* last_allocation_;
#endif

    /**
     * @brief Next page in the owning pool chain, or null at the end of the chain.
     */
    THeader* next_page_;

    /**
     * @brief Number of pool pages occupied by this backing allocation. Recommended range: positive.
     */
    size_t page_count_;
};

}  // namespace XOS::TSCC::PP

#endif
