/**
 * @file animation-keyframe.h
 * @brief Declares a pose at a percentage of an animation traversal.
 */

#ifndef NXR_UI_VIEW_ANIMATION_KEYFRAME_H
#define NXR_UI_VIEW_ANIMATION_KEYFRAME_H

#include "easing.h"

#include "include/core/SkMatrix.h"

#include <cmath>
#include <optional>

namespace XOS::UI {

/**
 * @brief Sets one or more properties at a normalized position in the playback duration.
 */
struct AnimationKeyframe {
    /**
     * @brief Position in the traversal, from zero to one.
     */
    double offset_ = 0;

    /**
     * @brief Opacity at this position, from zero to one, or empty to omit the property.
     */
    std::optional<float> opacity_;

    /**
     * @brief Finite affine transform at this position, or empty to omit the property.
     */
    std::optional<SkMatrix> transform_;

    /**
     * @brief Easing of each incoming property segment, or empty to inherit the animation easing.
     */
    std::optional<Easing> easing_;

    /**
     * @brief Layout dimensions in logical points. A zero dimension is a valid collapsed state.
     */
    std::optional<float> width_;

    /**
     * @brief Layout height in logical pixels for this animation sample.
     */
    std::optional<float> height_;

    /**
     * @brief Check that the dimensions can be interpolated.
     * @param size Requested dimensions.
     * @return True if the size is valid for interpolation.
     */
    [[nodiscard]] static bool ValidSize(std::optional<float> size) noexcept {
        return !size || (*size >= 0 && std::isfinite(*size));
    }
};

}

#endif
