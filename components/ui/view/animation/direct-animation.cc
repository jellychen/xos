/**
 * @file direct-animation.cc
 * @brief Transfers transform velocity across successive direct spring animations.
 */

#include "direct-animation.h"

#include <algorithm>

namespace XOS::UI::Detail {

/**
 * @brief Prepare a tween and inherit motion only when its old sample still owns the base pose.
 * @param current Current pose drawn from the target.
 * @param values Validated properties containing a transform.
 * @param options Timing for the new forward traversal.
 * @param previous Live tween eligible to transfer motion, or null.
 * @param rotation Rotation applied to the content.
 * @param update Update.
 */
DirectAnimation::DirectAnimation(
    const AnimationPose&                  current,
    const AnimationValues&                values,
    const AnimationOptions&               options,
    const DirectAnimation*                previous,
    std::optional<double>                 rotation,
    std::function<void(Element&, double)> update)
    : tween_(current, values, options.easing_, rotation),
      easing_(AnimationTween::GetTiming(values, options).easing_),
      duration_(options.duration_),
      update_(std::move(update)) {
    if (!previous || !previous->position_ || *previous->position_ == 1 ||
        previous->Sample(*previous->position_).transform_ != current.transform_) {
        return;
    }

    /*
     * Sample around the rendered pose so a missed frame does not affect the measured velocity.
     */
    constexpr double kStep    = 0.0001;
    const auto       position = *previous->position_;
    const auto       first    = std::max(0.0, position - kStep);
    const auto       last     = std::min(1.0, position + kStep);
    const auto       interval = (last - first) * previous->duration_.count() / duration_.count();
    const auto       incoming = tween_.MeasureTransformVelocity(
        *previous->Sample(first).transform_, *previous->Sample(last).transform_, interval);
    if (std::ranges::any_of(incoming, [](double value) { return value != 0; })) {
        velocity_ = incoming;
        position_ = 0;
    }
}

/**
 * @brief Evaluate the trajectory with the incoming spring response applied to the transform.
 * @param position Linear traversal position.
 * @param eased Eased.
 * @return Resolved endpoint values for the sampled time.
 */
AnimationPose DirectAnimation::Sample(double position, double* eased) const noexcept {
    const auto* velocity = velocity_ ? &*velocity_ : nullptr;
    double      weight   = 0;
    const auto  progress = easing_.Evaluate(position, velocity ? &weight : nullptr);
    if (eased) {
        *eased = progress;
    }
    AnimationPose sample;
    tween_.Sample(sample, progress, velocity, weight);
    return sample;
}

/**
 * @brief Update the current pose through the element's usual invalidation paths.
 * @param target Element that owns playback.
 * @param position Linear traversal position.
 */
void DirectAnimation::operator()(Element& target, double position) {
    position_ = position;
    double progress;
    AnimationTween::Apply(target, Sample(position, &progress));
    if (update_) {
        update_(target, progress);
    }
}

}
