/**
 * @file sampling.h
 * @brief Evaluate immutable animation tracks without mutating their targets.
 */

#ifndef NXR_ANIMATION_SAMPLING_H
#define NXR_ANIMATION_SAMPLING_H

#include "track.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Interpolate a validated transform track at its clip-local time.
 * @param track Translation, scale or rotation curve containing at least one sample.
 * @param time Seconds from the start of the action's current loop.
 * @return Interpolated value in XYZW order for rotations.
 */
glm::vec4 SampleTransform(const AnimationTrack& track, float time);

/**
 * @brief Interpolate a validated Morph curve in track component order.
 * @param track Full or sparse Morph track containing at least one sample.
 * @param time Seconds from the start of the action's current loop.
 * @param sampled Destination span with one entry per keyed target.
 */
void SampleMorph(const AnimationTrack& track, float time, std::span<float> sampled);

}  // namespace XOS::Nerion::Detail
#endif
