/**
 * @file iterator.h
 * @brief Incremental cache enumeration.
 */

#ifndef CACHE_DISK_ITERATOR_H
#define CACHE_DISK_ITERATOR_H

#include "entry.h"

namespace XOS::CacheDisk {

/**
 * @brief Single-consumer cursor retaining storage without pinning the entire cache.
 * @details Concurrent mutations may remove or replace unvisited entries.
 */
class Iterator {
public:

    /**
     * @brief Opens the next visible entry without touching its recency.
     * @return Pinned entry or null at the end.
     */
    [[nodiscard]] std::shared_ptr<Entry> Next();

private:

    friend class Cache;

    /**
     * @brief Captures a finite row bound.
     * @param cache Source database.
     */
    explicit Iterator(const Cache& cache);

    /**
     * @brief Shared directory lifetime.
     */
    Cache cache_;

    /**
     * @brief Last visited row, initially before the first entry.
     */
    std::int64_t last_ = 0;

    /**
     * @brief Upper row bound at construction.
     */
    std::int64_t limit_ = 0;
};

}

#endif
