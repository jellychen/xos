/**
 * @file animation-values.h
 * @brief Declares typed tween endpoints for component properties.
 */

#ifndef NXR_UI_VIEW_ANIMATION_VALUES_H
#define NXR_UI_VIEW_ANIMATION_VALUES_H

#include "animation-keyframes.h"

namespace XOS::UI {

/**
 * @brief Defines endpoints and optional intermediate keyframes for animated properties.
 * @details For endpoint-only tweens, an omitted endpoint uses the current value. Within a
 *          timeline, that value is the pose resolved from earlier clips at this clip's start.
 */
struct AnimationValues {
    /**
     * @brief Destination opacity between zero and one.
     */
    std::optional<float> opacity_;

    /**
     * @brief Destination finite affine transform.
     */
    std::optional<SkMatrix> transform_;

    /**
     * @brief Explicit starting opacity between zero and one.
     */
    std::optional<float> from_opacity_;

    /**
     * @brief Explicit starting finite affine transform.
     */
    std::optional<SkMatrix> from_transform_;

    /**
     * @brief Layout dimensions in logical points. A zero dimension is a valid collapsed state.
     */
    std::optional<float> width_;

    /**
     * @brief Layout height in logical pixels for this animation sample.
     */
    std::optional<float> height_;

    /**
     * @brief Initial width captured before interpolating the layout.
     */
    std::optional<float> from_width_;

    /**
     * @brief Initial height captured before interpolating the layout.
     */
    std::optional<float> from_height_;

    /**
     * @brief Determine whether the animation values has width.
     * @return True when the animation values has width.
     */
    [[nodiscard]] bool HasWidth() const noexcept {
        return width_ || from_width_ || keyframes_.HasWidth();
    }

    /**
     * @brief Determine whether the animation values has height.
     * @return True when the animation values has height.
     */
    [[nodiscard]] bool HasHeight() const noexcept {
        return height_ || from_height_ || keyframes_.HasHeight();
    }

    /**
     * @brief Optional percentage keyframes sampled on the same playback clock.
     * @details A keyframe at zero or one overrides the corresponding endpoint. Each property
     *          starts at its explicit or current value and holds its last keyframe if there is
     *          no explicit destination. Properties omitted by a frame skip that frame.
     */
    AnimationKeyframes keyframes_;

    /**
     * @brief Check whether opacity is set by an endpoint or a keyframe.
     * @return True when opacity participates in this tween.
     */
    [[nodiscard]] bool HasOpacity() const noexcept {
        return opacity_ || from_opacity_ || keyframes_.HasOpacity();
    }

    /**
     * @brief Check whether the transform is set by an endpoint or a keyframe.
     * @return True when the transform participates in this tween.
     */
    [[nodiscard]] bool HasTransform() const noexcept {
        return transform_ || from_transform_ || keyframes_.HasTransform();
    }

    /**
     * @brief Check that at least one property has valid endpoints.
     * @return True if every supplied value is supported.
     */
    [[nodiscard]] bool IsValid() const noexcept {
        const auto validOpacity = [](const std::optional<float>& value) {
            return !value || (*value >= 0 && *value <= 1);
        };
        const auto validTransform = [](const std::optional<SkMatrix>& value) {
            return !value || (value->isFinite() && !value->hasPerspective());
        };
        return keyframes_.IsValid() &&
               (HasOpacity() || HasTransform() || HasWidth() || HasHeight()) &&
               AnimationKeyframe::ValidSize(width_) && AnimationKeyframe::ValidSize(height_) &&
               AnimationKeyframe::ValidSize(from_width_) &&
               AnimationKeyframe::ValidSize(from_height_) && validOpacity(opacity_) &&
               validOpacity(from_opacity_) && validTransform(transform_) &&
               validTransform(from_transform_);
    }
};

}

#endif
