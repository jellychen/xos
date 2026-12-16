/**
 * @file pack-cursor.h
 * @brief Non-owning resume offsets for the bounded free-space scan.
 */

#ifndef STRATA_FS_PACK_CURSOR_H
#define STRATA_FS_PACK_CURSOR_H

#include <array>
#include <cstdint>

namespace XOS::Strata::Detail {

/**
 * @brief Private to one locked engine. No cursor is required for crash recovery.
 */
struct PackCursor {
    /**
     * @brief Invalidate all hints on any unrelated committed revision.
     */
    std::int64_t revision_ = -1;

    /**
     * @brief Inclusive free-space search and exclusive payload search bounds.
     */
    std::int64_t hole_ = 0, before_ = 0;

    /**
     * @brief Proven lower bound and minimum seen in the current reverse scan.
     */
    std::int64_t minimum_ = 1, smallest_ = INT64_MAX;

    /**
     * @brief An exhausted scan need not revisit impossible fragments until the next change.
     */
    bool done_ = false;

    /**
     * @brief Recent rejected suffixes. Each holds the inclusive start offset and a
     * proven minimum stored size above it. Replacement loses only an optimization.
     */
    std::array<std::array<std::int64_t, 2>, 32> suffixes_{};
    unsigned                                    next_ = 0;
};

}

#endif
