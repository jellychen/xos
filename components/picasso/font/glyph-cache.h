/**
 * @file glyph-cache.h
 * @brief Reusable mappings and unhinted outlines for an immutable TrueType font.
 */

#ifndef XOS_PICASSO_FONT_GLYPH_CACHE_H
#define XOS_PICASSO_FONT_GLYPH_CACHE_H

#include "glyph-cache-options.h"
#include "glyph-mapping.h"
#include "glyph-mask.h"
#include "glyph-cache-stats.h"
#include "true-type-font.h"
#include "text-options.h"
#include "text-metrics.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace XOS::Picasso {

class TextLayout;

namespace Detail {
class TextTile;
}

/**
 * @brief Retains bounded Unicode mappings, em-normalized paths, and sized paths.
 * @details Use one instance per rendering thread or synchronize access. The borrowed font
 * must outlive the cache. Returned outlines can outlive both the cache and font.
 */
class GlyphCache {
public:

    /**
     * @brief Configures a cache for the given font without decoding any outlines.
     * @param font Immutable font borrowed until cache destruction.
     * @param options Independent cache limits.
     */
    explicit GlyphCache(const TrueTypeFont& font, GlyphCacheOptions options = {});

    /**
     * @brief Gets the font supplying advances and line metrics.
     * @return The immutable font borrowed at construction.
     */
    [[nodiscard]] const TrueTypeFont& Font() const noexcept {
        return font_;
    }

    /**
     * @brief Disallows borrowing a temporary font.
     * @param font Temporary font that would expire while the cache is still live.
     * @param options Cache limits.
     */
    GlyphCache(TrueTypeFont&& font, GlyphCacheOptions options = {}) = delete;

    /**
     * @brief Finds a glyph for a Unicode scalar and caches missing results as well.
     * @param codepoint Unicode scalar value.
     * @return Glyph ID or zero for an unsupported scalar.
     * @throws std::invalid_argument If the font character map is malformed.
     */
    [[nodiscard]] std::uint16_t GlyphIndex(char32_t codepoint);

    /**
     * @brief Resolves a character and its design-unit advance in a single cache lookup.
     * @param codepoint Unicode scalar to measure.
     * @return Font-specific glyph index and horizontal advance, including for missing characters.
     */
    [[nodiscard]] GlyphMapping Lookup(char32_t codepoint);

    /**
     * @brief Gets an exact A8 bitmap keyed by glyph, em size, fractional position and coverage.
     * @param glyph Font-specific glyph index.
     * @param size Positive font em size.
     * @param phase Fractional parts of the baseline, each in [0, 1).
     * @param antialias Grayscale or binary coverage.
     * @param tolerance Maximum outline approximation error in pixels.
     * @return Shared immutable mask, or null if the raster exceeds max_mask_pixels_.
     */
    [[nodiscard]] std::shared_ptr<const GlyphMask> Mask(
        std::uint16_t glyph,
        double        size,
        Point         phase     = {},
        Antialias     antialias = Antialias::GRAY,
        double        tolerance = 0.1);

    /**
     * @brief Reads bitmap reuse counters and current storage.
     * @return Snapshot for this font cache.
     */
    [[nodiscard]] GlyphCacheStats Stats() const noexcept {
        return mask_stats_;
    }

    /**
     * @brief Gets a sized outline at baseline origin, retaining its result across evictions.
     * @param glyph Valid glyph ID.
     * @param size Em size in drawing units.
     * @return Immutable path that can be drawn by translating the canvas to a baseline.
     * @throws std::invalid_argument If the glyph, size or outline is invalid.
     */
    [[nodiscard]] std::shared_ptr<const Path> Outline(std::uint16_t glyph, double size);

    /**
     * @brief Measures a string for layout without allocating glyph outlines or raster masks.
     * @param text UTF-8 label.
     * @param options Font size, width constraint and line spacing.
     * @return Logical size, line count and first and last baselines relative to the block top.
     */
    [[nodiscard]] TextMetrics MeasureText(std::string_view text, const TextOptions& options = {});

    /**
     * @brief Resolves drawable lines and reuses the most recent bounded label with identical
     * options.
     * @param text UTF-8 contents, copied only when retained.
     * @param options Font size, line spacing, maximum width and alignment.
     * @return Immutable layout valid independently of this cache and font.
     */
    [[nodiscard]] std::shared_ptr<const TextLayout> Layout(
        std::string_view   text,
        const TextOptions& options = {});

private:

    friend class Detail::TextTile;

    /**
     * @brief Resolves coverage for a standalone glyph or part of a compound winding fill.
     * @param glyph Font glyph index.
     * @param size Em size in user units.
     * @param phase Fractional baseline coordinates.
     * @param antialias Coverage mode.
     * @param tolerance Curve flattening tolerance.
     * @param compound Whether rectangular contours are part of a larger analytic path.
     * @return Retainable A8 mask or null for the vector fallback.
     */
    [[nodiscard]] std::shared_ptr<const GlyphMask> ResolveMask(
        std::uint16_t glyph,
        double        size,
        Point         phase,
        Antialias     antialias,
        double        tolerance,
        bool          compound);

    /**
     * @brief One retained outline and the complete key used to validate a hit.
     */
    struct Entry {
        /**
         * @brief Font glyph identifier in this cache key.
         */
        std::uint16_t glyph_ = 0;

        /**
         * @brief Em size in drawing units for a scaled entry.
         */
        double size_ = 0;

        /**
         * @brief Shared immutable outline retained by the entry.
         */
        std::shared_ptr<const Path> path_;
    };

    /**
     * @brief Reads or decodes the outline at the font's em-normalized scale.
     * @param glyph Valid glyph ID.
     * @return Immutable em-normalized path at the baseline origin.
     */
    [[nodiscard]] std::shared_ptr<const Path> DesignOutline(std::uint16_t glyph);

    /**
     * @brief Immutable font borrowed for the cache lifetime.
     */
    const TrueTypeFont& font_;

    /**
     * @brief Largest outline eligible for retention, in path commands.
     */
    std::size_t max_commands_;

    /**
     * @brief Direct-mapped cache of Unicode scalar to glyph ID.
     */
    std::vector<GlyphMapping> mappings_;

    /**
     * @brief Direct-mapped cache of em-normalized glyph outlines.
     */
    std::vector<Entry> outlines_;

    /**
     * @brief Direct-mapped cache of scaled outlines keyed by glyph and size.
     */
    std::vector<Entry> scaled_;

    /**
     * @brief Maximum source bytes of the most recent layout eligible for retention.
     */
    std::size_t max_layout_bytes_;

    /**
     * @brief Owned contents used to detect edits to the caller's text buffer.
     */
    std::string layout_text_;

    /**
     * @brief Complete set of line-breaking and placement options for the retained label.
     */
    TextOptions layout_options_;

    /**
     * @brief Last layout retained within the configured text and path limits.
     */
    std::shared_ptr<const TextLayout> layout_;

    /**
     * @brief Four-way bitmap cache buckets with immutable masks and last-use timestamps.
     */
    std::vector<std::pair<std::shared_ptr<const GlyphMask>, std::uint64_t>> mask_slots_;

    /**
     * @brief Maximum bytes retained in all bitmap slots.
     */
    std::size_t mask_budget_;

    /**
     * @brief Maximum pixels in one requested bitmap, including uncached requests.
     */
    std::size_t mask_limit_;

    /**
     * @brief Monotonic access sequence for bitmap eviction.
     */
    std::uint64_t mask_clock_ = 0;

    /**
     * @brief Bitmap counters and current retained coverage bytes.
     */
    GlyphCacheStats mask_stats_;

    /**
     * @brief Last bounded colorized label assembled from glyph masks.
     */
    std::shared_ptr<const Detail::TextTile> text_tile_;
};

}

#endif
