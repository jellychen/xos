/**
 * @file raster-bounds.cc
 * @brief Clipping and pixel enclosures for primitive raster geometry.
 */

#include "raster-bounds.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace XOS::Picasso::Detail {

/**
 * @brief Intersects an integer rectangle with image bounds.
 * @param x Requested left edge, which may be negative.
 * @param y Requested top edge, which may be negative.
 * @param width Requested extent on the x axis.
 * @param height Requested extent on the y axis.
 * @param targetWidth Width of the destination.
 * @param targetHeight Height of the destination.
 * @return Valid pixel bounds, or empty bounds.
 */
RasterBounds
ClipRectangle(int x, int y, int width, int height, int targetWidth, int targetHeight) noexcept {
    const int  left   = std::max(0, x);
    const int  top    = std::max(0, y);
    const auto right  = std::min<std::int64_t>(targetWidth, static_cast<std::int64_t>(x) + width);
    const auto bottom = std::min<std::int64_t>(targetHeight, static_cast<std::int64_t>(y) + height);

    /*
     * Convert end coordinates only after clipping rejects out-of-range negative ends.
     */
    if (left >= right || top >= bottom) {
        return {};
    }
    return {left, top, static_cast<int>(right), static_cast<int>(bottom)};
}

/**
 * @brief Rounds continuous path bounds outwards before intersecting the target.
 * @param spans Filled trapezoids.
 * @param clip Signed raster bounds in path coordinates.
 * @return Enclosing pixel rectangle clipped to the image.
 */
RasterBounds ClipTrapezoids(std::span<const Trapezoid> spans, RasterBounds clip) noexcept {
    if (spans.empty()) {
        return {};
    }

    /*
     * The sweep sorts bands vertically. Horizontal extrema can occur in any band.
     */
    double left  = clip.right_;
    double right = clip.left_;
    for (const auto& span : spans) {
        left  = std::min({left, span.top_left_, span.bottom_left_});
        right = std::max({right, span.top_right_, span.bottom_right_});
    }
    return {
        std::max(clip.left_, static_cast<int>(std::floor(left))),
        std::max(clip.top_, static_cast<int>(std::floor(spans.front().top_))),
        std::min(clip.right_, static_cast<int>(std::ceil(right))),
        std::min(clip.bottom_, static_cast<int>(std::ceil(spans.back().bottom_))),
    };
}

}
