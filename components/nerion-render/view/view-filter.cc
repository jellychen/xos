/**
 * @file view-filter.cc
 * @brief Validates and constructs filters used when a View is composited.
 */

#include "view-filter.h"

#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Validate the normalized amount before constructing the immutable filter.
 * @param kind Operation applied by the compositor.
 * @param amount Normalized amount validated during construction.
 */
ViewFilter::ViewFilter(Kind kind, float amount) : kind_(kind), amount_(amount) {
    if (!(amount >= 0 && amount <= 1)) {
        throw std::invalid_argument("A view filter amount must be between zero and one");
    }
}

/**
 * @brief Blend toward luminance. Zero preserves the original color and one is fully grayscale.
 * @param amount Grayscale mix in [0, 1].
 * @return Color filter for a completed view.
 */
ViewFilter ViewFilter::Grayscale(float amount) {
    return ViewFilter{Kind::GRAYSCALE, amount};
}

/**
 * @brief Scale the entire group's premultiplied color and alpha by an amount in [0, 1].
 * @param amount Group opacity in [0, 1].
 * @return Alpha filter for a completed view.
 */
ViewFilter ViewFilter::Opacity(float amount) {
    return ViewFilter{Kind::OPACITY, amount};
}

}  // namespace XOS::Nerion
