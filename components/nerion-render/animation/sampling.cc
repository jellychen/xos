/**
 * @file sampling.cc
 * @brief Sample discrete, linear and cubic transform and Morph keyframes.
 */

#include "sampling.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Find the bracketing samples, collapsing STEP and clamped endpoints to one key.
 * @param track Animation track being evaluated or imported.
 * @param time Animation or sample time used in this operation.
 * @details Equal-time keys preserve the leading value when approached from below and select
 *          the last value when sampled at that instant. No sampled interval has zero length.
 * @return Indices of the keys bracketing the requested animation time.
 */
std::pair<std::size_t, std::size_t> SampleKeys(const AnimationTrack& track, float time) {
    // Clamp samples outside the range. An exact hit at the first timestamp must still
    // reach the upper-bound search in case there are multiple authored keys at that time.
    if (time < track.times_.front()) {
        return {0, 0};
    }
    if (time >= track.times_.back()) {
        const auto last = track.times_.size() - 1;
        return {last, last};
    }
    // The right key has a timestamp strictly after the sample, including at a repeated key.
    const auto right = static_cast<std::size_t>(
        std::ranges::upper_bound(track.times_, time) - track.times_.begin());
    const auto left = right - 1;
    const bool singleKey =
        track.times_[left] == time || track.interpolation_ == AnimationTrack::Interpolation::STEP;
    return {left, singleKey ? left : right};
}

/**
 * @brief Evaluate a cubic glTF segment with tangents scaled by the elapsed time.
 * @return Interpolated value between the two keyframes.
 */
template <class Value>
Value Hermite(Value left, Value right, Value outgoing, Value incoming, float t) {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return (2 * t3 - 3 * t2 + 1) * left + (t3 - 2 * t2 + t) * outgoing +
           (-2 * t3 + 3 * t2) * right + (t3 - t2) * incoming;
}

}  // namespace

/**
 * @brief Check that every timestamp can be sampled without reading past a curve's keys.
 * @param track Source timeline and interpolation rule, possibly with repeated timestamps.
 * @param keyCount Total number of packed elements for the property.
 * @param components Vector width, or one for packed transform keys.
 * @throws std::invalid_argument For a malformed timeline or partial value group.
 */
void ValidateTrack(const AnimationTrack& track, std::size_t keyCount, std::size_t components) {
    const auto groups = track.interpolation_ == AnimationTrack::Interpolation::CUBIC_SPLINE ? 3 : 1;
    const auto stride = components * groups;
    // Repeated timestamps still encode their incoming and outgoing values.
    if (stride == 0 || keyCount % stride || keyCount / stride != track.times_.size() ||
        !std::ranges::is_sorted(track.times_) ||
        std::ranges::any_of(track.times_, [](float time) { return !std::isfinite(time); })) {
        throw std::invalid_argument("Invalid animation track timestamps or key count");
    }
}

/**
 * @brief Evaluate a track using its declared interpolation.
 * @param track Animation track being evaluated or imported.
 * @param time Animation or sample time used in this operation.
 * @return Evaluated animation value at the supplied time.
 */
glm::vec4 SampleTransform(const AnimationTrack& track, float time) {
    const bool cubic = track.interpolation_ == AnimationTrack::Interpolation::CUBIC_SPLINE;
    const auto key   = [&](std::size_t index) {
        return glm::make_vec4(track.keys_[cubic ? 3 * index + 1 : index].data());
    };
    const auto [left, right] = SampleKeys(track, time);
    if (left == right) {
        return key(left);
    }
    const auto  p  = key(left);
    const auto  q  = key(right);
    const float dt = track.times_[right] - track.times_[left];
    const float t  = (time - track.times_[left]) / dt;
    if (cubic) {
        const auto out = glm::make_vec4(track.keys_[3 * left + 2].data()) * dt;
        const auto in  = glm::make_vec4(track.keys_[3 * right].data()) * dt;
        return Hermite(p, q, out, in, t);
    }
    if (track.property_ == AnimationTrack::Property::ROTATION) {
        const auto rotation =
            glm::slerp(glm::quat{p.w, p.x, p.y, p.z}, glm::quat{q.w, q.x, q.y, q.z}, t);
        return {rotation.x, rotation.y, rotation.z, rotation.w};
    }
    return glm::mix(p, q, t);
}

/**
 * @brief Sample Morph components without overwriting application or scene target state.
 * @param track Validated Morph curve containing ordered keys and optional tangents.
 * @param time Current clip-local time in seconds.
 * @param sampled Writable span in track component order.
 */
void SampleMorph(const AnimationTrack& track, float time, std::span<float> sampled) {
    const auto count         = sampled.size();
    const bool cubic         = track.interpolation_ == AnimationTrack::Interpolation::CUBIC_SPLINE;
    const auto stride        = count * (cubic ? 3 : 1);
    const auto [left, right] = SampleKeys(track, time);
    const auto leftKey       = left * stride + (cubic ? count : 0);
    const auto rightKey      = right * stride + (cubic ? count : 0);
    if (left == right) {
        // STEP samples and clamped endpoints read one value group, without its tangents.
        std::ranges::copy(std::span{track.weight_keys_}.subspan(leftKey, count), sampled.begin());
        return;
    }
    const float duration = track.times_[right] - track.times_[left];
    const float t        = (time - track.times_[left]) / duration;
    for (std::size_t i = 0; i < count; ++i) {
        const float p = track.weight_keys_[leftKey + i];
        const float q = track.weight_keys_[rightKey + i];
        if (cubic) {
            // glTF tangents are rates per second. Scale them once by this segment's duration.
            const float outgoing = track.weight_keys_[leftKey + count + i] * duration;
            const float incoming = track.weight_keys_[rightKey - count + i] * duration;
            sampled[i]           = Hermite(p, q, outgoing, incoming, t);
        } else {
            sampled[i] = std::lerp(p, q, t);
        }
    }
}

}  // namespace XOS::Nerion::Detail
