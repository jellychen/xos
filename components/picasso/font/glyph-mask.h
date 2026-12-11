/**
 * @file glyph-mask.h
 * @brief Immutable eight-bit glyph coverage and baseline-relative metrics.
 */

#ifndef XOS_PICASSO_FONT_GLYPH_MASK_H
#define XOS_PICASSO_FONT_GLYPH_MASK_H

#include "../geometry/antialias.h"
#include "../geometry/pixel-rect.h"
#include "../geometry/point.h"

#include <cstdint>
#include <span>
#include <vector>

namespace XOS::Picasso {

/**
 * @brief Describes a rasterized glyph relative to the integer part of its baseline.
 */
struct GlyphMaskInfo {
    /**
     * @brief Font-specific glyph identifier.
     */
    std::uint16_t glyph_;

    /**
     * @brief Font em size in user units.
     */
    double size_;

    /**
     * @brief Exact fractional baseline coordinates, each in [0, 1).
     */
    Point phase_;

    /**
     * @brief Coverage mode used by this raster.
     */
    Antialias antialias_;

    /**
     * @brief Maximum curve approximation error in pixels.
     */
    double tolerance_;

    /**
     * @brief Scaled horizontal advance independent of the ink bounds.
     */
    double advance_;

    /**
     * @brief Pixel bounds relative to the floored baseline origin; top is signed.
     */
    PixelRect bounds_;
};

/**
 * @brief Owns tightly packed A8 glyph coverage independent of the source font and cache.
 */
class GlyphMask {
public:

    /**
     * @brief Borrows the glyph's positioning, advance and raster settings.
     * @return Metrics valid for the lifetime of the mask.
     */
    [[nodiscard]] const GlyphMaskInfo& Info() const noexcept {
        return info_;
    }

    /**
     * @brief Reads the mask width.
     * @return Number of visible pixel columns.
     */
    [[nodiscard]] int Width() const noexcept {
        return info_.bounds_.right_ - info_.bounds_.left_;
    }

    /**
     * @brief Reads the mask height.
     * @return Number of visible pixel rows.
     */
    [[nodiscard]] int Height() const noexcept {
        return info_.bounds_.bottom_ - info_.bounds_.top_;
    }

    /**
     * @brief Reads the row stride of the eight-bit mask.
     * @return Bytes per row.
     */
    [[nodiscard]] std::size_t RowBytes() const noexcept {
        return static_cast<std::size_t>(Width());
    }

    /**
     * @brief Reads one visible row of coverage, with zero transparent and 255 fully covered.
     * @param y Zero-based row inside the mask.
     * @return Borrowed contiguous A8 pixels.
     */
    [[nodiscard]] std::span<const std::uint8_t> Row(int y) const noexcept {
        return std::span(pixels_).subspan(static_cast<std::size_t>(y) * RowBytes(), RowBytes());
    }

private:

    friend class GlyphCache;

    /**
     * @brief Baseline-relative positioning information and all rasterization inputs.
     */
    GlyphMaskInfo info_{};

    /**
     * @brief Whether the standalone contour uses the special box rasterizer.
     */
    bool rectangular_ = false;

    /**
     * @brief Whether a rectangular contour used analytic compound-path coverage.
     */
    bool compound_ = false;

    /**
     * @brief Coverage for every pixel inside the glyph's conservative raster bounds.
     */
    std::vector<std::uint8_t> pixels_;
};

}

#endif
