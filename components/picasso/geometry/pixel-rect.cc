/**
 * @file pixel-rect.cc
 * @brief Exact half-open rectangle comparisons and intersections.
 */

#include "pixel-rect.h"

#include <algorithm>

namespace XOS::Picasso {

/**
 * @brief Computes the common interval on each axis using integer comparisons.
 * @param other Second rectangle.
 * @return The intersection.
 */
PixelRect PixelRect::Intersect(PixelRect other) const noexcept {
    return {
        std::max(left_, other.left_),
        std::max(top_, other.top_),
        std::min(right_, other.right_),
        std::min(bottom_, other.bottom_),
    };
}

}
