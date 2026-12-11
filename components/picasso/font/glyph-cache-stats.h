/**
 * @file glyph-cache-stats.h
 * @brief Per-font glyph mask cache counters and resident storage.
 */

#ifndef XOS_PICASSO_FONT_GLYPH_CACHE_STATS_H
#define XOS_PICASSO_FONT_GLYPH_CACHE_STATS_H

#include <cstddef>
#include <cstdint>

namespace XOS::Picasso {

/**
 * @brief Snapshot of bitmap cache activity. External references may outlive cache eviction.
 */
struct GlyphCacheStats {
    /**
     * @brief Number of requested glyph bitmaps served from the cache.
     */
    std::uint64_t mask_hits_ = 0;

    /**
     * @brief Number of bitmap lookups requiring rasterization or vector fallback.
     */
    std::uint64_t mask_misses_ = 0;

    /**
     * @brief Number of retained masks removed to make room.
     */
    std::uint64_t mask_evictions_ = 0;

    /**
     * @brief Number of glyph masks currently retained.
     */
    std::size_t mask_entries_ = 0;

    /**
     * @brief Coverage bytes held by retained masks, excluding slot metadata.
     */
    std::size_t mask_bytes_ = 0;
};

}

#endif
