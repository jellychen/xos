/**
 * @file glyph-cache-options.h
 * @brief Capacity controls for decoded font caches.
 */

#ifndef XOS_PICASSO_FONT_GLYPH_CACHE_OPTIONS_H
#define XOS_PICASSO_FONT_GLYPH_CACHE_OPTIONS_H

#include <cstddef>

namespace XOS::Picasso {

/**
 * @brief Independently sizes each per-font cache. Zero disables the corresponding cache.
 */
struct GlyphCacheOptions {
    /**
     * @brief Maximum number of cached Unicode mappings, including missing glyphs.
     */
    std::size_t mapping_entries_ = 256;

    /**
     * @brief Maximum number of decoded outlines retained in em units.
     */
    std::size_t outline_entries_ = 64;

    /**
     * @brief Maximum number of sized outlines retained across glyphs and sizes.
     */
    std::size_t scaled_entries_ = 32;

    /**
     * @brief Largest path eligible for retention in an outline cache, in path commands.
     */
    std::size_t max_commands_per_entry_ = 2048;

    /**
     * @brief Maximum UTF-8 byte length of the most recent retained string. Zero disables reuse.
     */
    std::size_t max_layout_bytes_ = 512;

    /**
     * @brief Maximum number of retained glyph bitmaps. Zero disables bitmap reuse.
     */
    std::size_t mask_entries_ = 128;

    /**
     * @brief Maximum retained A8 pixel bytes shared by all bitmap slots.
     */
    std::size_t mask_bytes_ = 256 * 1024;

    /**
     * @brief Largest individual raster in pixels. Larger glyphs use vector outlines.
     */
    std::size_t max_mask_pixels_ = 16384;
};

}

#endif
