/**
 * @file animation-tween.cc
 * @brief Builds and applies samples for typed animation values.
 */

#include "animation-tween.h"

#include "animation-keyframe-tween.h"
#include "../base/element.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {

/**
 * @brief Cache the transform decomposition over the lifetime of the tween.
 * @param current Current values before this tween starts.
 * @param values Explicit endpoints of each animated property.
 * @param easing Default curve for a keyframe segment.
 * @param rotation Rotation applied to the content.
 */
AnimationTween::AnimationTween(
    const AnimationPose&   current,
    const AnimationValues& values,
    const Easing&          easing,
    std::optional<double>  rotation) {
    if (!values.keyframes_.GetFrames().empty()) {
        keyframes_ = std::make_shared<const AnimationKeyframeTween>(current, values, easing);
        return;
    }
    if (values.HasWidth()) {
        width_.emplace(
            values.from_width_.value_or(*current.width_), values.width_.value_or(*current.width_));
    }
    if (values.HasHeight()) {
        height_.emplace(
            values.from_height_.value_or(*current.height_),
            values.height_.value_or(*current.height_));
    }
    if (values.HasOpacity()) {
        opacity_.emplace(
            values.from_opacity_.value_or(*current.opacity_),
            values.opacity_.value_or(*current.opacity_));
    }
    if (values.HasTransform()) {
        transform_.emplace(
            values.from_transform_.value_or(*current.transform_),
            values.transform_.value_or(*current.transform_),
            rotation);
    }
}

/**
 * @brief Keep keyframe offsets in linear clock time so each segment can ease independently.
 * @param values Input property animation.
 * @param options Original playback options.
 * @return Timing to pass to the playback clock.
 */
AnimationOptions AnimationTween::GetTiming(
    const AnimationValues&  values,
    const AnimationOptions& options) noexcept {
    auto timing = options;
    if (!values.keyframes_.GetFrames().empty()) {
        timing.easing_ = Easing{};
    }
    return timing;
}

/**
 * @brief Convert prior samples into the coordinate space of the new endpoint interpolation.
 * @param before Matrix just before interruption.
 * @param after Matrix just after interruption.
 * @param interval Time between samples, normalized to the new duration.
 * @return Velocity per normalized duration.
 */
AffineInterpolation::Velocity AnimationTween::MeasureTransformVelocity(
    const SkMatrix& before,
    const SkMatrix& after,
    double          interval) noexcept {
    return transform_->MeasureVelocity(before, after, interval);
}

/**
 * @brief Sample only fields that have not already been supplied by a later timeline clip.
 * @param sample Values to fill.
 * @param progress Eased progress for endpoints or linear progress for keyframes.
 * @param velocity Optional initial velocity of a spring transform.
 * @param weight Current contribution of a unit of initial velocity.
 */
void AnimationTween::Sample(
    AnimationPose&                       sample,
    double                               progress,
    const AffineInterpolation::Velocity* velocity,
    double                               weight) const noexcept {
    if (keyframes_) {
        keyframes_->Sample(sample, progress);
        return;
    }
    const auto dimension = [progress](auto p) {
        return static_cast<float>(std::max(0.0, std::lerp(p.first, p.second, progress)));
    };
    if (!sample.width_ && width_) {
        sample.width_ = dimension(*width_);
    }
    if (!sample.height_ && height_) {
        sample.height_ = dimension(*height_);
    }
    if (!sample.opacity_ && opacity_) {
        const auto [from, to] = *opacity_;
        sample.opacity_ = static_cast<float>(std::lerp(from, to, std::clamp(progress, 0.0, 1.0)));
    }
    if (!sample.transform_ && transform_) {
        sample.transform_ = transform_->Sample(progress, velocity, weight);
    }
}

/**
 * @brief Apply typed property samples through the element's usual invalidation paths.
 * @param target Element whose base properties are animated.
 * @param values Resolved values indexed by property.
 */
void AnimationTween::Apply(Element& target, const AnimationPose& values) {
    if (values.width_ && values.height_) {
        target.SetSize(SkSize::Make(*values.width_, *values.height_));
    } else if (values.width_) {
        target.SetWidth(*values.width_);
    } else if (values.height_) {
        target.SetHeight(*values.height_);
    }
    if (values.opacity_) {
        static_cast<void>(target.SetOpacity(*values.opacity_));
    }
    if (values.transform_) {
        static_cast<void>(target.SetTransform(*values.transform_));
    }
}

}
