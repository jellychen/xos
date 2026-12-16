/**
 * @file space.h
 * @brief Physical and logical accounting for an open volume.
 */

#ifndef STRATA_FS_SPACE_H
#define STRATA_FS_SPACE_H

#include <cstdint>

namespace XOS::Strata {

/**
 * @brief Space measured at a single serialization point, in bytes.
 */
struct Space {
    /**
     * @brief Host file length, including reserved address gaps.
     */
    std::int64_t volume_ = 0;

    /**
     * @brief Free content and metadata bytes, including a trimmable tail.
     */
    std::int64_t reusable_ = 0;

    /**
     * @brief Bytes in unique payloads, including history and segments awaiting collection.
     */
    std::int64_t payload_ = 0;

    /**
     * @brief Uncompressed bytes of unique ordinary pages, excluding holes and encrypted pages.
     */
    std::int64_t raw_ = 0;

    /**
     * @brief Free host bytes available to the current user.
     */
    std::int64_t available_ = 0;

    /**
     * @brief Content stream length including interior holes, excluding metadata stripes.
     */
    std::int64_t content_end_ = 0;

    /**
     * @brief Combined free bytes, size of the largest free extent and count of interior holes.
     */
    std::int64_t holes_ = 0, largest_hole_ = 0, fragments_ = 0;

    /**
     * @brief Committed immutable tree bytes and the live redo interval for the LOG backend.
     * @details SQLite has no such in-container log and returns zero for both.
     */
    std::int64_t metadata_pages_ = 0, metadata_log_ = 0;

    /**
     * @brief LOG storage object including the arena, allocated page slabs and merge scratch.
     * @details Excludes optional mappings, caller output and engine content caches.
     */
    std::int64_t metadata_memory_ = 0;

    /**
     * @brief LOG transactions awaiting root publication, zero for SQLite.
     * @details Includes private writeback batches that cannot be replayed after a restart.
     */
    std::int64_t wal_transactions_ = 0;
};

}

#endif
