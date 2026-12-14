/**
 * @file stats.h
 * @brief Atomic snapshot of logical capacity and cache activity.
 */

#ifndef CACHE_DISK_STATS_H
#define CACHE_DISK_STATS_H

#include <cstdint>

namespace XOS::CacheDisk {

/**
 * @brief Directory-wide counters. Activity starts at first open and ends on final close.
 */
struct Stats {
    /**
     * @brief Visible generations.
     */
    std::int64_t entries_ = 0;

    /**
     * @brief Logical bytes charged to the active quota.
     */
    std::int64_t bytes_ = 0;

    /**
     * @brief Shared quota in bytes.
     */
    std::int64_t capacity_ = 0;

    /**
     * @brief Completed reads that resolved a generation, including EOF.
     */
    std::int64_t hits_ = 0;

    /**
     * @brief Completed reads of absent keys.
     */
    std::int64_t misses_ = 0;

    /**
     * @brief Committed stream write operations.
     */
    std::int64_t writes_ = 0;

    /**
     * @brief Whole entries removed by capacity enforcement.
     */
    std::int64_t evictions_ = 0;
};

}

#endif
