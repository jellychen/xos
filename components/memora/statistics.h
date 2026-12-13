/**
 * @file statistics.h
 * @brief Observability for pacing and benchmark validation.
 */

#ifndef COMPONENTS_MEMORA_STATISTICS_H
#define COMPONENTS_MEMORA_STATISTICS_H

#include <cstddef>
#include <cstdint>

namespace XOS::Memora {

/**
 * @brief A consistent snapshot copied under the heap registry lock.
 */
struct Statistics {
    /**
     * @brief Completed sweeps and live snapshot objects after the most recent sweep.
     */
    std::uint64_t cycles_ = 0;
    std::size_t   live_   = 0;

    /**
     * @brief Total reclaimed objects across all completed sweeps.
     */
    std::uint64_t reclaimed_ = 0;

    /**
     * @brief Span bytes currently reserved, historical maximum and next collection goal.
     */
    std::size_t reserved_bytes_ = 0;
    std::size_t peak_bytes_     = 0;
    std::size_t goal_bytes_     = 0;

    /**
     * @brief Unleased empty pages in bytes, included in reserved_bytes_.
     */
    std::size_t cached_bytes_ = 0;

    /**
     * @brief Fresh page allocations avoided by reusing already empty spans.
     */
    std::uint64_t reused_pages_ = 0;

    /**
     * @brief Leaf lifetimes replaced in place, published at snapshot or detach. Excludes swept
     * cells.
     */
    std::uint64_t recycled_ = 0;

    /**
     * @brief Completed cycles with actual helper work, and total scan words claimed by helpers.
     */
    std::uint64_t parallel_cycles_ = 0;
    std::uint64_t helper_blocks_   = 0;

    /**
     * @brief Maximum handshake plus stopped time for a single pause in nanoseconds.
     */
    std::uint64_t max_pause_ns_ = 0;

    /**
     * @brief Total handshake count and number taking at least one millisecond.
     */
    std::uint64_t pauses_      = 0;
    std::uint64_t long_pauses_ = 0;
};

}

#endif
