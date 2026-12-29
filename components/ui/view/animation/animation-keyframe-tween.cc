/**
 * @file animation-keyframe-tween.cc
 * @brief Compiles and samples sparse keyframes with per-segment easing.
 */

#include "animation-keyframe-tween.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Append the intervals for one property from its explicit keyframes.
 * @param segments Destination in chronological order.
 * @param frames Valid keyframes shared by the properties.
 * @param property Member pointer selecting the animated property.
 * @param current Original property used for a missing starting endpoint.
 * @param from Explicit starting endpoint, if supplied.
 * @param to Explicit destination, if supplied.
 * @param easing Default curve for each incoming interval.
 * @param interpolate Factory for the interpolation state between two property values.
 */
template <class Segment, class Value, class Interpolate>
void BuildSegments(
    std::vector<Segment>&              segments,
    std::span<const AnimationKeyframe> frames,
    std::optional<Value> AnimationKeyframe::* property,
    const Value&                              current,
    const std::optional<Value>&               from,
    const std::optional<Value>&               to,
    const Easing&                             easing,
    Interpolate                               interpolate) {
    segments.reserve(frames.size() + 1);
    double start = 0;
    Value  value = from.value_or(current);
    bool   keyed = false;
    for (const auto& frame : frames) {
        const auto& destination = frame.*property;
        if (!destination) {
            continue;
        }
        if (frame.offset_ > start) {
            segments.push_back(
                {start,
                 frame.offset_,
                 frame.easing_.value_or(easing),
                 interpolate(value, *destination)});
        }
        start = frame.offset_;
        value = *destination;
        keyed = true;
    }

    /*
     * A property with its final keyframe before the end holds its value unless assigned a
     * destination. A plain from-only endpoint still returns to the captured value.
     */
    if (start < 1) {
        segments.push_back(
            {start, 1, easing, interpolate(value, to.value_or(keyed ? value : current))});
    }
}

/**
 * @brief Find and sample the segment covering the requested position.
 * @param segments Nonempty ordered intervals covering the entire traversal.
 * @param progress Linear playback position from zero to one.
 * @param interpolate Function resolving a value from the prepared segment and eased progress.
 * @return Interpolated value for this property.
 */
template <class Segment, class Interpolate>
auto SampleSegments(
    const std::vector<Segment>& segments,
    double                      progress,
    Interpolate                 interpolate) noexcept {
    const auto segment = std::ranges::lower_bound(segments, progress, {}, &Segment::end_);
    const auto time    = (progress - segment->start_) / (segment->end_ - segment->start_);
    return interpolate(segment->interpolation_, segment->easing_.Evaluate(time));
}

}

/**
 * @brief Prepare segments only for properties owned by this animation.
 * @param current Captured property values.
 * @param values Valid animation endpoints and ordered frames.
 * @param easing Inherited timing curve for segments.
 */
AnimationKeyframeTween::AnimationKeyframeTween(
    const AnimationPose&   current,
    const AnimationValues& values,
    const Easing&          easing) {
    const auto frames    = values.keyframes_.GetFrames();
    const auto endpoints = [](float a, float b) { return std::pair{a, b}; };
    if (values.HasWidth()) {
        BuildSegments(
            width_,
            frames,
            &AnimationKeyframe::width_,
            *current.width_,
            values.from_width_,
            values.width_,
            easing,
            endpoints);
    }
    if (values.HasHeight()) {
        BuildSegments(
            height_,
            frames,
            &AnimationKeyframe::height_,
            *current.height_,
            values.from_height_,
            values.height_,
            easing,
            endpoints);
    }
    if (values.HasOpacity()) {
        BuildSegments(
            opacity_,
            frames,
            &AnimationKeyframe::opacity_,
            *current.opacity_,
            values.from_opacity_,
            values.opacity_,
            easing,
            [](float from, float to) { return std::pair{from, to}; });
    }
    if (values.HasTransform()) {
        BuildSegments(
            transform_,
            frames,
            &AnimationKeyframe::transform_,
            *current.transform_,
            values.from_transform_,
            values.transform_,
            easing,
            [](const SkMatrix& from, const SkMatrix& to) { return AffineInterpolation(from, to); });
    }
}

/**
 * @brief Resolve each unclaimed property at the current traversal position.
 * @param sample Values already supplied by overlapping clips plus this sample's results.
 * @param progress Linear position in the traversal.
 */
void AnimationKeyframeTween::Sample(AnimationPose& sample, double progress) const noexcept {
    const auto dimension = [](auto endpoints, double eased) {
        return static_cast<float>(
            std::max(0.0, std::lerp(endpoints.first, endpoints.second, eased)));
    };
    if (!sample.width_ && !width_.empty()) {
        sample.width_ = SampleSegments(width_, progress, dimension);
    }
    if (!sample.height_ && !height_.empty()) {
        sample.height_ = SampleSegments(height_, progress, dimension);
    }
    if (!sample.opacity_ && !opacity_.empty()) {
        sample.opacity_ = SampleSegments(opacity_, progress, [](auto endpoints, double eased) {
            return static_cast<float>(
                std::lerp(endpoints.first, endpoints.second, std::clamp(eased, 0.0, 1.0)));
        });
    }
    if (!sample.transform_ && !transform_.empty()) {
        sample.transform_ =
            SampleSegments(transform_, progress, [](const auto& interpolation, double eased) {
                return interpolation.Sample(eased);
            });
    }
}

}
