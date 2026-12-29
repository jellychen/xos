/**
 * @file animation-keyframes.h
 * @brief Holds immutable keyframes shared by a direct animation or timeline clips.
 */

#ifndef NXR_UI_VIEW_ANIMATION_KEYFRAMES_H
#define NXR_UI_VIEW_ANIMATION_KEYFRAMES_H

#include "animation-keyframe.h"

#include <initializer_list>
#include <memory>
#include <span>
#include <vector>

namespace XOS::UI {

/**
 * @brief Owns an ordered list of percentage keyframes for use in AnimationValues.
 */
class AnimationKeyframes final {
public:

    /**
     * @brief Represent an animation with no keyframes.
     */
    AnimationKeyframes() noexcept = default;

    /**
     * @brief Copy the sequence so a timeline can retain it after the source expires.
     * @param frames Keyframes at strictly increasing offsets, each with at least one property.
     */
    AnimationKeyframes(std::initializer_list<AnimationKeyframe> frames);

    /**
     * @brief Copy a sequence created at runtime.
     * @param frames Borrowed sequence at strictly increasing offsets.
     */
    explicit AnimationKeyframes(std::span<const AnimationKeyframe> frames);

    /**
     * @brief Obtain the keyframes in playback order.
     * @return View valid for the lifetime of any copy retaining this sequence.
     */
    [[nodiscard]] std::span<const AnimationKeyframe> GetFrames() const noexcept;

    /**
     * @brief Check that the stored keyframes can be used by a tween.
     * @return True for an empty sequence or a sequence with valid properties and offsets.
     */
    [[nodiscard]] bool IsValid() const noexcept;

    /**
     * @brief Query whether any keyframe sets opacity.
     * @return True when the sequence owns this property.
     */
    [[nodiscard]] bool HasOpacity() const noexcept;

    /**
     * @brief Query whether any keyframe sets the transform.
     * @return True when the sequence owns this property.
     */
    [[nodiscard]] bool HasTransform() const noexcept;

    /**
     * @brief Determine whether the animation keyframes has width.
     * @return True when the animation keyframes has width.
     */
    [[nodiscard]] bool HasWidth() const noexcept {
        return width_;
    }

    /**
     * @brief Determine whether the animation keyframes has height.
     * @return True when the animation keyframes has height.
     */
    [[nodiscard]] bool HasHeight() const noexcept {
        return height_;
    }

private:

    /**
     * @brief Shared immutable input used to stage the same animation for several targets.
     */
    std::shared_ptr<const std::vector<AnimationKeyframe>> frames_;

    /**
     * @brief Cached validation result for the complete sequence.
     */
    bool valid_ = true;

    /**
     * @brief Whether the sequence supplies at least one opacity value.
     */
    bool opacity_ = false;

    /**
     * @brief Whether the sequence supplies at least one transform value.
     */
    bool transform_ = false;

    /**
     * @brief Layout width in logical pixels for this animation sample.
     */
    bool width_ = false;

    /**
     * @brief Layout height in logical pixels for this animation sample.
     */
    bool height_ = false;
};

}

#endif
