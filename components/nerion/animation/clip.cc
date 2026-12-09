/**
 * @file clip.cc
 * @brief Convert absolute animation keys to deltas while preserving their interpolation.
 */

#include "clip.h"
#include "sampling.h"

#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

using Property = AnimationTrack::Property;

/**
 * @brief Report the stored number of value and tangent groups at each key.
 * @param track Authored animation curve.
 * @return Three for cubic splines and one for direct values.
 */
std::size_t KeyGroups(const AnimationTrack& track) noexcept {
    return track.interpolation_ == AnimationTrack::Interpolation::CUBIC_SPLINE ? 3 : 1;
}

/**
 * @brief Identify corresponding tracks in clips bound to the same scene.
 * @param track Curve to convert into deltas.
 * @param other Potential reference for the curve.
 * @return True when the two tracks address the same node property or Morph controls.
 */
bool Matches(const AnimationTrack& track, const AnimationTrack& other) noexcept {
    if (track.property_ != other.property_ || other.times_.empty()) {
        return false;
    }
    if (track.property_ == Property::MORPH_WEIGHTS) {
        return !track.morph_.owner_before(other.morph_) &&
               !other.morph_.owner_before(track.morph_) &&
               track.morph_indices_ == other.morph_indices_;
    }
    return !track.node_.owner_before(other.node_) && !other.node_.owner_before(track.node_);
}

/**
 * @brief Validate a nonempty Morph curve's component count from its key storage.
 * @param track Full or sparse Morph curve to sample.
 * @return Number of scalar influences stored per value group.
 * @throws std::invalid_argument For malformed keys or incompatible sparse indices.
 */
std::size_t MorphWidth(const AnimationTrack& track) {
    const auto width = track.weight_keys_.size() / track.times_.size() / KeyGroups(track);
    if (width > MorphWeights::capacity_ ||
        (!track.morph_indices_.empty() && track.morph_indices_.size() != width)) {
        throw std::invalid_argument("Invalid additive Morph track width");
    }
    Detail::ValidateTrack(track, track.weight_keys_.size(), width);
    return width;
}

/**
 * @brief Reference scalar weights without altering the slopes of cubic curves.
 * @param track Destination curve copied from the absolute clip.
 * @param reference Matching full or sparse reference curve.
 * @param time Reference sample time in seconds.
 */
void ConvertMorph(AnimationTrack& track, const AnimationTrack& reference, float time) {
    const auto width = MorphWidth(track);
    if (MorphWidth(reference) != width) {
        throw std::invalid_argument("Additive Morph reference and target widths differ");
    }
    std::array<float, MorphWeights::capacity_> values;
    Detail::SampleMorph(reference, time, std::span{values}.first(width));
    const auto stride = width * KeyGroups(track);
    const auto offset = KeyGroups(track) == 3 ? width : 0;
    // A constant offset does not change the in or out derivatives of a scalar channel.
    for (std::size_t i = offset; i < track.weight_keys_.size(); i += stride) {
        for (std::size_t component = 0; component < width; ++component) {
            track.weight_keys_[i + component] -= values[component];
        }
    }
}

/**
 * @brief Remove one absolute translation, scale or rotation from every target key.
 * @param track Destination curve copied from the absolute clip.
 * @param reference Matching transform property and target.
 * @param time Reference sample time in seconds.
 */
void ConvertTransform(AnimationTrack& track, const AnimationTrack& reference, float time) {
    Detail::ValidateTrack(track, track.keys_.size(), 1);
    Detail::ValidateTrack(reference, reference.keys_.size(), 1);
    const auto rest = Detail::SampleTransform(reference, time);
    if (track.property_ == Property::ROTATION) {
        const glm::quat rotation{rest.w, rest.x, rest.y, rest.z};
        const float     length = glm::dot(rotation, rotation);
        if (!std::isfinite(length) || length <= 0) {
            throw std::invalid_argument("Additive reference rotation must be finite and nonzero");
        }
        const auto inverse = glm::conjugate(glm::normalize(rotation));
        // Left multiplication is linear in the key, so cubic quaternion tangents rotate too.
        for (auto& key : track.keys_) {
            const auto delta = inverse * glm::quat{key[3], key[0], key[1], key[2]};
            key              = {delta.x, delta.y, delta.z, delta.w};
        }
        return;
    }
    const auto groups = KeyGroups(track);
    // Translation and scale are component deltas. Cubic tangent groups stay as authored.
    for (std::size_t i = groups == 3 ? 1 : 0; i < track.keys_.size(); i += groups) {
        const auto delta = glm::make_vec4(track.keys_[i].data()) - rest;
        track.keys_[i]   = {delta.x, delta.y, delta.z, delta.w};
    }
}

}  // namespace

/**
 * @brief Copy an animation into delta form without modifying its live actions or bindings.
 * @param clip Absolute source clip to copy.
 * @param referenceTime Finite time in seconds used for every reference channel.
 * @param referenceClip Optional clip from which to sample the reference pose.
 * @return An independently owned clip interpreted as deltas by the mixer.
 * @throws std::invalid_argument For malformed reference time or matched key data.
 */
std::shared_ptr<const AnimationClip> MakeClipAdditive(
    const AnimationClip& clip,
    float                referenceTime,
    const AnimationClip* referenceClip) {
    if (!std::isfinite(referenceTime)) {
        throw std::invalid_argument("Additive animation reference time must be finite");
    }
    auto result         = std::make_shared<AnimationClip>(clip);
    result->blend_mode_ = AnimationBlendMode::ADDITIVE;
    for (std::size_t i = 0; i < result->tracks_.size(); ++i) {
        auto& track = result->tracks_[i];
        if (track.times_.empty()) {
            continue;
        }
        const auto* reference = &clip.tracks_[i];
        if (referenceClip && referenceClip != &clip) {
            const auto matching = std::ranges::find_if(
                referenceClip->tracks_, [&](const auto& key) { return Matches(track, key); });
            if (matching == referenceClip->tracks_.end()) {
                // A track without a reference is already authored in the intended delta space.
                continue;
            }
            reference = &*matching;
        }
        if (track.property_ == Property::MORPH_WEIGHTS) {
            ConvertMorph(track, *reference, referenceTime);
        } else {
            ConvertTransform(track, *reference, referenceTime);
        }
    }
    return result;
}

}  // namespace XOS::Nerion
