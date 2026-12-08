/**
 * @file animation-warp-fixture.cc
 * @brief Exercise action time warping without recording any render passes.
 */

#include "animation-warp-fixture.h"

#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/scene/morph-weights.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Encode each action's clip time as the value of one independent Morph influence.
 * @param weights Shared destination for comparing the two playback phases.
 * @param index Influence driven by this clip only.
 * @param length Clip duration in seconds. Zero produces a stationary clip.
 * @return Analytic clip whose influence equals its wrapped local time.
 */
std::shared_ptr<const AnimationClip>
MakePhaseClip(const std::shared_ptr<MorphWeights>& weights, std::size_t index, float length) {
    auto clip            = std::make_shared<AnimationClip>();
    clip->duration_      = length;
    auto& track          = clip->tracks_.emplace_back();
    track.property_      = AnimationTrack::Property::MORPH_WEIGHTS;
    track.morph_         = weights;
    track.morph_indices_ = {index};
    track.times_         = {0};
    track.weight_keys_   = {0};
    // A stationary clip has one key. A moving clip uses slope one to expose its local time.
    if (length > 0) {
        track.times_.push_back(length);
        track.weight_keys_.push_back(length);
    }
    return clip;
}

/**
 * @brief Check both weighted phases against their expected samples.
 * @param weights Morph destination written by the mixer.
 * @param outgoing Expected outgoing weighted phase.
 * @param incoming Expected incoming weighted phase.
 */
void ExpectPhases(const MorphWeights& weights, float outgoing, float incoming) {
    const auto      values     = weights.Values();
    constexpr float kTolerance = 1e-6f;
    if (!(std::abs(values[0] - outgoing) < kTolerance &&
          std::abs(values[1] - incoming) < kTolerance)) {
        throw std::runtime_error("Warped crossfade did not produce the expected clip phases");
    }
}

}  // namespace

/**
 * @brief Verify a 2 s to 4 s crossfade, absolute seeks and restart behavior.
 */
void VerifyAnimationWarp() {
    // Separate channels expose the speed of both actions without relying on a rendered image.
    const auto     weights = std::make_shared<MorphWeights>(2);
    AnimationMixer mixer;
    const auto     fast  = mixer.ClipAction(MakePhaseClip(weights, 0, 2));
    const auto     slow  = mixer.ClipAction(MakePhaseClip(weights, 1, 4));
    const auto     still = mixer.ClipAction(MakePhaseClip(weights, 1, 0));

    fast.Play().CrossFadeTo(slow, 1, true);
    // Three.js frame updates use the end-of-step speeds (0.875, 1.75) then (0.75, 1.5).
    mixer.Update(0.25);
    ExpectPhases(*weights, 0.1640625f, 0.109375f);
    mixer.Update(0.25);
    ExpectPhases(*weights, 0.203125f, 0.40625f);

    // Absolute seeks integrate the ramp and produce the same phases in either seek direction.
    mixer.SetTime(0.5);
    ExpectPhases(*weights, 0.21875f, 0.4375f);
    mixer.SetTime(0.25);
    ExpectPhases(*weights, 0.17578125f, 0.1171875f);
    mixer.SetTime(0.5);
    ExpectPhases(*weights, 0.21875f, 0.4375f);
    mixer.Update(0.5);
    ExpectPhases(*weights, 0, 1.375f);
    mixer.Update(0.25);
    ExpectPhases(*weights, 0, 1.625f);
    mixer.Update(-0.25);
    ExpectPhases(*weights, 0, 1.375f);
    mixer.Update(4);
    ExpectPhases(*weights, 0, 1.375f);

    // The existing two-argument form keeps each action at its ordinary playback speed.
    fast.Play().CrossFadeTo(slow, 1);
    mixer.Update(0.5);
    ExpectPhases(*weights, 0.25f, 0.25f);

    // Restarting clears old phase state. A stationary target only fades its weight.
    fast.Play().CrossFadeTo(still, 1, true);
    mixer.Update(0.5);
    ExpectPhases(*weights, 0.25f, 0);
    fast.Play().CrossFadeTo(slow, 0, true);
    mixer.Update(0.25);
    ExpectPhases(*weights, 0, 0.25f);
}

/**
 * @brief Verify action-local playback modes with two clips driven by the same mixer.
 */
void VerifyAnimationLoops() {
    // A nonzero original value distinguishes holding the first key from releasing a layer.
    const auto weights = std::make_shared<MorphWeights>(2);
    weights->Set(0, 0.125f);
    AnimationMixer mixer;
    const auto     first  = mixer.ClipAction(MakePhaseClip(weights, 0, 2));
    const auto     second = mixer.ClipAction(MakePhaseClip(weights, 1, 4));

    first.SetLoop(AnimationLoop::ONCE).Play();
    mixer.Update(1.25);
    ExpectPhases(*weights, 1.25f, 0);
    mixer.Update(0.75);
    ExpectPhases(*weights, 0.125f, 0);
    first.PlayTogether();
    mixer.Update(0.25);
    ExpectPhases(*weights, 0.25f, 0);
    first.SetClampWhenFinished();
    mixer.Update(6);
    ExpectPhases(*weights, 2, 0);
    mixer.SetTime(2.5);
    ExpectPhases(*weights, 0.5f, 0);

    first.SetLoop(AnimationLoop::REPEAT, 2).Play();
    mixer.SetTime(2);
    ExpectPhases(*weights, 0, 0);
    mixer.Update(2);
    ExpectPhases(*weights, 2, 0);

    first.SetLoop(AnimationLoop::PING_PONG, 2).Play();
    mixer.SetTime(2);
    ExpectPhases(*weights, 2, 0);
    mixer.Update(0.5);
    ExpectPhases(*weights, 1.5f, 0);
    mixer.Update(18);
    ExpectPhases(*weights, 0, 0);
    first.SetLoop(AnimationLoop::PING_PONG, 3).Play();
    mixer.Update(80);
    ExpectPhases(*weights, 2, 0);

    // A restored unlimited action supports signed seeks on either side of its activation.
    first.SetLoop(AnimationLoop::PING_PONG).Play();
    mixer.SetTime(-2.5);
    ExpectPhases(*weights, 1.5f, 0);
    first.SetLoop(AnimationLoop::REPEAT).Play();
    second.PlayTogether();
    mixer.Update(0.5);
    first.SetPaused().SetPaused();
    mixer.Update(1);
    ExpectPhases(*weights, 0.5f, 1.5f);
    mixer.SetTime(2);
    ExpectPhases(*weights, 0.5f, 2);
    first.SetPaused(false).SetPaused(false);
    mixer.Update(0.25);
    ExpectPhases(*weights, 0.75f, 2.25f);

    // A paused action holds during a warped fade while the second action and blend advance.
    first.Play().CrossFadeTo(second.SetLoop(AnimationLoop::ONCE).SetClampWhenFinished(), 1, true);
    mixer.Update(0.25);
    second.SetPaused();
    mixer.Update(0.25);
    ExpectPhases(*weights, 0.265625f, 0.21875f);
    second.SetPaused(false);
    mixer.Update(0.5);
    ExpectPhases(*weights, 0.125f, 0.9375f);
    mixer.Update(4);
    ExpectPhases(*weights, 0.125f, 4);

    // Zero repeat count still gives the caller a complete traversal.
    first.SetLoop(AnimationLoop::REPEAT, 0).SetClampWhenFinished(false).Play();
    mixer.Update(1.5);
    ExpectPhases(*weights, 1.5f, 0);
    mixer.Update(0.5);
    ExpectPhases(*weights, 0.125f, 0);
}

}  // namespace XOS::Nerion::test
