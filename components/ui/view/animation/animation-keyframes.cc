/**
 * @file animation-keyframes.cc
 * @brief Validates and retains keyframe input once for reuse across clips and targets.
 */

#include "animation-keyframes.h"

namespace XOS::UI {

/**
 * @brief Copy a brace-enclosed keyframe sequence.
 * @param frames Ordered keyframe definitions.
 */
AnimationKeyframes::AnimationKeyframes(std::initializer_list<AnimationKeyframe> frames)
    : AnimationKeyframes(std::span(frames.begin(), frames.size())) {
}

/**
 * @brief Validate and retain a sequence supplied by the caller.
 * @param frames Borrowed playback sequence.
 */
AnimationKeyframes::AnimationKeyframes(std::span<const AnimationKeyframe> frames) {
    double previous = -1;
    for (const auto& frame : frames) {
        if (!(frame.offset_ >= 0 && frame.offset_ <= 1 && frame.offset_ > previous) ||
            (!frame.opacity_ && !frame.transform_ && !frame.width_ && !frame.height_) ||
            !AnimationKeyframe::ValidSize(frame.width_) ||
            !AnimationKeyframe::ValidSize(frame.height_) ||
            (frame.opacity_ && !(*frame.opacity_ >= 0 && *frame.opacity_ <= 1)) ||
            (frame.transform_ &&
             (!frame.transform_->isFinite() || frame.transform_->hasPerspective()))) {
            valid_ = false;
            return;
        }
        width_     = width_ || frame.width_.has_value();
        height_    = height_ || frame.height_.has_value();
        previous   = frame.offset_;
        opacity_   = opacity_ || frame.opacity_.has_value();
        transform_ = transform_ || frame.transform_.has_value();
    }
    if (!frames.empty()) {
        frames_ =
            std::make_shared<const std::vector<AnimationKeyframe>>(frames.begin(), frames.end());
    }
}

/**
 * @brief Read the immutable list in playback order.
 * @return Borrowed keyframes, or an empty view.
 */
std::span<const AnimationKeyframe> AnimationKeyframes::GetFrames() const noexcept {
    if (frames_) {
        return *frames_;
    }
    return {};
}

/**
 * @brief Read the cached validation result for the input.
 * @return True when the sequence can be used.
 */
bool AnimationKeyframes::IsValid() const noexcept {
    return valid_;
}

/**
 * @brief Query opacity ownership.
 * @return True when at least one keyframe supplies opacity.
 */
bool AnimationKeyframes::HasOpacity() const noexcept {
    return frames_ && opacity_;
}

/**
 * @brief Query transform ownership.
 * @return True when at least one keyframe supplies a transform.
 */
bool AnimationKeyframes::HasTransform() const noexcept {
    return frames_ && transform_;
}

}
