/**
 * @file text-tile.h
 * @brief Assembles exact reusable glyph coverage for small, solid text labels.
 */

#ifndef XOS_PICASSO_CORE_TEXT_TILE_H
#define XOS_PICASSO_CORE_TEXT_TILE_H

#include "../font/text-layout.h"
#include "../images/image.h"

namespace XOS::Picasso::Detail {

/**
 * @brief Baseline-relative glyph placement retained for incremental label updates.
 */
struct TextTileGlyph {
    /**
     * @brief Index of this glyph in the tile's font.
     */
    std::uint16_t index_;

    /**
     * @brief Baseline position including its exact fractional phase.
     */
    Point origin_;

    /**
     * @brief Conservative integer bounds of this glyph's ink.
     */
    PixelRect bounds_;
};

/**
 * @brief Holds the last small colorized text run and its complete raster key.
 */
class TextTile {
public:

    /**
     * @brief Draws a width-constrained label through the glyph mask cache.
     * @param target Current raster.
     * @param clip Rectangular raster-local clip.
     * @param text UTF-8 label.
     * @param cache Per-font caches and size budgets.
     * @param options Font size and line layout.
     * @param baseline First baseline after translation into raster coordinates.
     * @param antialias Binary or grayscale coverage.
     * @param tolerance Curve approximation tolerance.
     * @param color Premultiplied solid paint color.
     * @param opacity Additional uniform opacity.
     * @return True when handled, false when the general path renderer is required.
     */
    static bool Draw(
        Image&             target,
        PixelRect          clip,
        std::string_view   text,
        GlyphCache&        cache,
        const TextOptions& options,
        Point              baseline,
        Antialias          antialias,
        double             tolerance,
        std::uint32_t      color,
        unsigned           opacity);

private:

    /**
     * @brief Assembles independent glyph masks and resolves intersecting control hulls together.
     * @param text UTF-8 label to visit.
     * @param cache Font owning the source outlines and masks.
     * @param previous Previous tile with identical raster settings, or null.
     * @return Whether the complete label fits the configured raster budget.
     */
    bool Build(std::string_view text, GlyphCache& cache, const TextTile* previous);

    /**
     * @brief Retained UTF-8 label contents.
     */
    std::string text_;

    /**
     * @brief All settings affecting line breaks, advances and alignment.
     */
    TextOptions options_;

    /**
     * @brief Exact fractional part of the first raster baseline.
     */
    Point phase_;

    /**
     * @brief Binary or analytic glyph coverage.
     */
    Antialias antialias_;

    /**
     * @brief Curve flattening tolerance.
     */
    double tolerance_;

    /**
     * @brief Premultiplied text color before coverage.
     */
    std::uint32_t color_;

    /**
     * @brief Uniform paint opacity in [0, 255].
     */
    unsigned opacity_;

    /**
     * @brief Tile edges relative to the integer part of the baseline.
     */
    PixelRect bounds_{};

    /**
     * @brief Glyphs in layout order used to locate the unchanged part of an edited run.
     */
    std::vector<TextTileGlyph> glyphs_;

    /**
     * @brief Colorized glyph coverage, empty for a whitespace-only run.
     */
    std::unique_ptr<Image> image_;
};

}

#endif
