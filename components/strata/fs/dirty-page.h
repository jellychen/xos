/**
 * @file dirty-page.h
 * @brief Bounded coverage information for edits to a cached page.
 */

#ifndef STRATA_FS_DIRTY_PAGE_H
#define STRATA_FS_DIRTY_PAGE_H

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace XOS::Strata::Detail {

/**
 * @brief Track exact outer bounds and disjoint cells without allocating per write.
 */
struct DirtyPage {
    /**
     * @brief Track ordinary 4 KiB cells, widening them for pages larger than 256 KiB.
     * @param span Page size in bytes.
     * @return Bytes per cell for a fixed 64-bit mask.
     */
    static constexpr std::size_t CellSize(std::size_t span) noexcept {
        return std::max<std::size_t>(4096, (span + 63) / 64);
    }

    /**
     * @brief Inclusive first and exclusive last modified byte. Zero end denotes a clean page.
     */
    std::uint32_t start_ = 0, end_ = 0;

    /**
     * @brief Up to 64 dirty cells in ascending byte order, used for scattered overwrites.
     */
    std::uint64_t cells_ = 0;
};

}

#endif
