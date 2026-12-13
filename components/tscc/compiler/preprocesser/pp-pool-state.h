/**
 * @file pp-pool-state.h
 * @brief Stores the page and offset to restore when a pool scope is popped.
 */

#ifndef TSCC_PP_POOL_STATE_H
#define TSCC_PP_POOL_STATE_H

#include "pp-pool-alloc.h"

namespace XOS::TSCC::PP {

/**
 * @brief Stores the page and offset to restore when a pool scope is popped.
 */
struct TPoolAllocator::TAllocState {
    /**
     * @brief Saved allocation byte offset to restore when the scope is popped.
     */
    size_t offset_;

    /**
     * @brief Saved active page pointer; may be null when the scope began before any allocation.
     */
    THeader* page_;
};

}  // namespace XOS::TSCC::PP

#endif
