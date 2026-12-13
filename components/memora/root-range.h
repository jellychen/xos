/**
 * @file root-range.h
 * @brief Contiguous local roots for short-lived allocation batches.
 */

#ifndef COMPONENTS_MEMORA_ROOT_RANGE_H
#define COMPONENTS_MEMORA_ROOT_RANGE_H

#include "cell.h"
#include "root-run.h"

#include <cstddef>

namespace XOS::Memora::Detail {

/**
 * @brief A borrowed initialized prefix in a thread's private batch list.
 */
struct RootRange {
    /**
     * @brief Root array owned by the batch and number of initialized entries.
     */
    Cell**      cells_ = nullptr;
    std::size_t size_  = 0;

    /**
     * @brief Exact runs belonging to a local batch. The suffix uses individual cells.
     */
    RootRun*    runs_      = nullptr;
    std::size_t run_count_ = 0;
    std::size_t covered_   = 0;

    /**
     * @brief Inactive prefix available only until the collector begins its next snapshot.
     */
    std::size_t saved_runs_ = 0;

    /**
     * @brief Intrusive links. A detached node or empty sentinel points to itself.
     */
    RootRange* previous_ = this;
    RootRange* next_     = this;
};

}

#endif
