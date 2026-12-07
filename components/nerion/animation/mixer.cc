/**
 * @file mixer.cc
 * @brief Evaluate node transforms and mesh morph weights.
 */

#include "mixer.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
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
        track.times_[left] == time ||
        track.interpolation_ == AnimationTrack::Interpolation::STEP;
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

/**
 * @brief Evaluate a track using its declared interpolation.
 * @param track Animation track being evaluated or imported.
 * @param time Animation or sample time used in this operation.
 * @return Evaluated animation value at the supplied time.
 */
glm::vec4 Sample(const AnimationTrack& track, float time) {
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
 * @brief Interpolate full or sparse weight tracks without overwriting unkeyed controls.
 * @param track Animation track being evaluated or imported.
 * @param weights Morph, skinning, or interpolation weights consumed by the operation.
 * @param time Animation or sample time used in this operation.
 */
void SampleMorph(const AnimationTrack& track, MorphWeights& weights, float time) {
    const auto values = weights.Values();
    const auto count  = track.morph_indices_.empty() ? values.size() : track.morph_indices_.size();
    const bool cubic  = track.interpolation_ == AnimationTrack::Interpolation::CUBIC_SPLINE;
    const auto stride = count * (cubic ? 3 : 1);
    if (stride == 0 || count > values.size() || track.weight_keys_.size() % stride ||
        track.weight_keys_.size() / stride != track.times_.size()) {
        throw std::invalid_argument("Invalid morph animation track length");
    }
    const auto [left, right] = SampleKeys(track, time);
    const auto leftKey       = left * stride + (cubic ? count : 0);
    const auto rightKey      = right * stride + (cubic ? count : 0);
    const auto write         = [&](std::span<const float> keys) {
        if (track.morph_indices_.empty()) {
            weights.Set(keys);
            return;
        }
        // Publish once so a progressive channel resolves against all of this frame's changes.
        std::array<float, MorphWeights::capacity_> full;
        std::ranges::copy(values, full.begin());
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const auto index = track.morph_indices_[i];
            if (index >= values.size()) {
                throw std::invalid_argument("Morph animation refers to an unknown target");
            }
            full[index] = keys[i];
        }
        weights.Set(std::span{full}.first(values.size()));
    };
    if (left == right) {
        write(std::span{track.weight_keys_}.subspan(leftKey, count));
        return;
    }
    const float                                duration = track.times_[right] - track.times_[left];
    const float                                t        = (time - track.times_[left]) / duration;
    std::array<float, MorphWeights::capacity_> sampled;
    // Interpolate every target against the same key interval before publishing the complete pose.
    for (std::size_t i = 0; i < count; ++i) {
        const float p = track.weight_keys_[leftKey + i];
        const float q = track.weight_keys_[rightKey + i];
        if (cubic) {
            // glTF cubic tangents are rates per second. Hermite interpolation expects their
            // contribution over this interval.
            const float outgoing = track.weight_keys_[leftKey + count + i] * duration;
            const float incoming = track.weight_keys_[rightKey - count + i] * duration;
            sampled[i]           = Hermite(p, q, outgoing, incoming, t);
        } else {
            sampled[i] = std::lerp(p, q, t);
        }
    }
    write(std::span{sampled}.first(count));
}

}  // namespace

/**
 * @brief Bind the clip to its playback mixer.
 * @param mixer Mixer owning the playback state referenced by the action.
 * @param clip Animation clip to bind to this action.
 */
AnimationAction::AnimationAction(AnimationMixer& mixer, std::shared_ptr<const AnimationClip> clip)
    : mixer_(mixer), clip_(std::move(clip)) {
}

/**
 * @brief Start looping the clip at time zero.
 */
void AnimationAction::Play() const {
    mixer_.active_ = clip_;
    mixer_.SetTime(0);
}

/**
 * @brief Bind a clip selected from an asset's animations.
 * @param clip Clip shared by the resulting animation action.
 * @return Playback action bound to the selected clip and mixer.
 */
AnimationAction AnimationMixer::ClipAction(std::shared_ptr<const AnimationClip> clip) {
    if (!clip) {
        throw std::invalid_argument("Animation action requires a clip");
    }
    return {*this, std::move(clip)};
}

/**
 * @brief Advance playback by a finite delta in seconds.
 * @param delta Elapsed time in seconds.
 */
void AnimationMixer::Update(double delta) {
    SetTime(time_ + delta);
}

/**
 * @brief Sample a specified time immediately, wrapping at the clip duration.
 * @param time Playback time in seconds before wrapping at the clip duration.
 */
void AnimationMixer::SetTime(double time) {
    if (!active_) {
        return;
    }
    if (!std::isfinite(time)) {
        throw std::invalid_argument("Animation time must be finite");
    }
    const double duration = active_->duration_;
    time_                 = duration > 0 ? std::fmod(time, duration) : 0;
    // Normalize a negative remainder so playback can seek backward across the loop boundary.
    if (time_ < 0) {
        time_ += duration;
    }
    // Morph tracks write shared primitive state; transform tracks update the node once for its
    // whole subtree.
    for (const auto& track : active_->tracks_) {
        if (track.property_ == AnimationTrack::Property::MORPH_WEIGHTS) {
            if (const auto morph = track.morph_.lock(); morph && !track.times_.empty()) {
                SampleMorph(track, *morph, static_cast<float>(time_));
            }
            continue;
        }
        const auto node = track.node_.lock();
        // Clips borrow their targets so an expired node can be released
        // without leaving a dangling animation reference.
        if (!node || track.times_.empty()) {
            continue;
        }
        const auto value = Sample(track, static_cast<float>(time_));
        switch (track.property_) {
        case AnimationTrack::Property::POSITION:
            node->position_ = {value.x, value.y, value.z};
            break;
        case AnimationTrack::Property::SCALE:    node->scale_ = {value.x, value.y, value.z}; break;
        case AnimationTrack::Property::ROTATION: {
            const auto normalized = glm::normalize(value);
            node->quaternion_ = std::array{normalized.x, normalized.y, normalized.z, normalized.w};
            break;
        }
        case AnimationTrack::Property::MORPH_WEIGHTS: break;
        }
    }
}

}  // namespace XOS::Nerion
