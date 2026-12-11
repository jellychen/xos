/**
 * @file text-layout.h
 * @brief Reusable line metrics and positioned TrueType outlines.
 */

#ifndef XOS_PICASSO_FONT_TEXT_LAYOUT_H
#define XOS_PICASSO_FONT_TEXT_LAYOUT_H

#include "glyph-cache.h"
#include "text-line.h"
#include "text-metrics.h"
#include "text-options.h"

#include <string_view>

namespace XOS::Picasso {

namespace Detail {
class TextTile;
}

/**
 * @brief Lays out UTF-8 left-to-right. The finished value owns its lines and glyph contours.
 */
class TextLayout {
public:

    /**
     * @brief Measures advances, wraps words and positions outlines at line baselines.
     * @param text UTF-8 text borrowed only during layout. Invalid bytes map to U+FFFD.
     * @param cache Prepared glyph cache of the selected font, borrowed during construction.
     * @param options Em size, width, alignment and optional baseline spacing.
     * @throws std::invalid_argument For nonpositive width, invalid size or invalid spacing.
     */
    TextLayout(std::string_view text, GlyphCache& cache, const TextOptions& options = {});

    /**
     * @brief Measures the logical dimensions without creating a canvas, outlines or line storage.
     * @param text UTF-8 bytes borrowed only during measurement.
     * @param cache Font character mapping and horizontal metrics.
     * @param options Same maximum width, font size and line spacing used for drawing.
     * @return Longest line advance, total line height and line count. Empty input yields zeros.
     * @throws std::invalid_argument For nonpositive width, invalid size or invalid spacing.
     */
    [[nodiscard]] static TextMetrics
    Measure(std::string_view text, GlyphCache& cache, const TextOptions& options = {});

    /**
     * @brief Reads the measured width of the longest line.
     * @return Horizontal advance; a single overwide glyph can exceed max_width_.
     */
    [[nodiscard]] double Width() const noexcept {
        return width_;
    }

    /**
     * @brief Gets the logical height of the line boxes.
     * @return Line count multiplied by baseline spacing, in user units.
     */
    [[nodiscard]] double Height() const noexcept {
        return height_;
    }

    /**
     * @brief Gets the byte range, advance and origin of each line.
     * @return Line metrics borrowed for the layout lifetime.
     */
    [[nodiscard]] std::span<const TextLine> Lines() const noexcept {
        return lines_;
    }

    /**
     * @brief Copies positioned glyph contours into an independently editable path.
     * @param baseline User-space origin of the first baseline.
     * @return Winding geometry including every retained line.
     */
    [[nodiscard]] Path ToPath(Point baseline = {}) const;

    /**
     * @brief Gets the positioned outline relative to the first line's baseline.
     * @return Geometry borrowed for the layout lifetime.
     */
    [[nodiscard]] const Path& Outline() const noexcept {
        return *outline_;
    }

private:

    friend class Canvas;
    friend class Detail::TextTile;

    /**
     * @brief Visits visible glyph origins from the same streaming pass used by Measure.
     * @param text UTF-8 source.
     * @param cache Font supplying advances and character mapping.
     * @param options Wrapping and placement settings.
     * @param context State borrowed for all visits.
     * @param visit Receives each glyph index and its first-baseline-relative origin.
     */
    static void VisitGlyphs(
        std::string_view   text,
        GlyphCache&        cache,
        const TextOptions& options,
        void*              context,
        void (*visit)(void*, std::uint16_t, Point));

    /**
     * @brief Metrics for each line in visual top-to-bottom order.
     */
    std::vector<TextLine> lines_;

    /**
     * @brief Positioned contours of all visible glyphs.
     */
    std::shared_ptr<const Path> outline_;

    /**
     * @brief Largest measured line advance.
     */
    double width_ = 0;

    /**
     * @brief Logical height of all line boxes.
     */
    double height_ = 0;
};

}

#endif
