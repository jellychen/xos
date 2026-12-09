/**
 * @file animation-warp-fixture.cc
 * @brief Exercise action time warping without recording any render passes.
 */

#include "animation-warp-fixture.h"

#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/scene/morph-weights.h"

#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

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

/**
 * @brief Observe boundary counts and verify a callback can switch clips after pose evaluation.
 */
void VerifyAnimationEvents() {
    const auto     weights   = std::make_shared<MorphWeights>(2);
    const auto     shortClip = MakePhaseClip(weights, 0, 2);
    const auto     longClip  = MakePhaseClip(weights, 1, 4);
    AnimationMixer mixer;
    const auto     first  = mixer.ClipAction(shortClip);
    const auto     second = mixer.ClipAction(longClip);

    // The listener sees the completed pose and can retain each event beyond the update.
    std::vector<AnimationEvent> events;
    float                       observedPose = -1;
    mixer.SetEventCallback([&](const AnimationEvent& event) {
        observedPose = weights->Values()[0];
        events.push_back(event);
    });
    const auto expect =
        [&](std::size_t count, AnimationEventType type, std::int64_t loopDelta, int direction) {
            if (events.size() != count || events.back().clip_ != shortClip ||
                events.back().type_ != type || events.back().loop_delta_ != loopDelta ||
                events.back().direction_ != direction) {
                throw std::runtime_error("Animation mixer emitted an incorrect playback event");
            }
        };
    const auto expectObservedPose = [&](float expected) {
        if (observedPose != expected) {
            throw std::runtime_error("Animation callback observed an uncommitted pose");
        }
    };

    first.Play();
    mixer.Update(1.25);
    mixer.Update(0.75);
    expect(1, AnimationEventType::LOOP, 1, 1);
    expectObservedPose(0);
    mixer.Update(5.5);
    expect(2, AnimationEventType::LOOP, 2, 1);
    mixer.Update(-4.5);
    expect(3, AnimationEventType::LOOP, -2, -1);

    // Absolute seeks, paused frames and zero steps simply sample the existing pose.
    mixer.SetTime(7.5);
    first.SetPaused();
    mixer.Update(2);
    mixer.Update(0);
    expect(3, AnimationEventType::LOOP, -2, -1);
    first.SetPaused(false);
    mixer.Update(0.5);
    expect(4, AnimationEventType::LOOP, 1, 1);

    first.SetLoop(AnimationLoop::ONCE).SetClampWhenFinished().Play();
    mixer.Update(3);
    expect(5, AnimationEventType::FINISHED, 0, 1);
    expectObservedPose(2);
    mixer.Update(1);
    expect(5, AnimationEventType::FINISHED, 0, 1);
    mixer.SetTime(1.5);
    mixer.Update(-2);
    expect(6, AnimationEventType::FINISHED, 0, -1);

    // A large step that finishes several traversals emits a single completion event.
    first.SetLoop(AnimationLoop::PING_PONG, 2).Play();
    mixer.Update(10);
    expect(7, AnimationEventType::FINISHED, 0, 1);
    expectObservedPose(0);

    first.SetLoop(AnimationLoop::REPEAT).Play();
    mixer.Update(1e100);
    expect(8, AnimationEventType::LOOP, std::numeric_limits<std::int64_t>::max(), 1);
    mixer.Update(-1e100);
    expect(9, AnimationEventType::LOOP, std::numeric_limits<std::int64_t>::min(), -1);

    // The handler can start an incoming action and remove itself at the boundary.
    first.Play();
    mixer.SetEventCallback([&](const AnimationEvent& event) {
        if (event.clip_ == shortClip && event.type_ == AnimationEventType::LOOP) {
            first.CrossFadeTo(second, 0);
            mixer.SetEventCallback({});
        }
    });
    mixer.Update(1.75);
    ExpectPhases(*weights, 1.75f, 0);
    mixer.Update(0.25);
    mixer.Update(0.5);
    ExpectPhases(*weights, 0, 0.5f);

    // Already collected events use the original callback for the remainder of the batch.
    first.Play();
    second.PlayTogether();
    std::vector<std::shared_ptr<const AnimationClip>> previousRecipients;
    unsigned                                          nextRecipients = 0;
    mixer.SetEventCallback([&](const AnimationEvent& event) {
        previousRecipients.push_back(event.clip_);
        if (event.clip_ == shortClip) {
            second.Stop();
            mixer.SetEventCallback([&](const AnimationEvent&) { ++nextRecipients; });
        }
    });
    mixer.Update(4);
    mixer.Update(2);
    if (previousRecipients != std::vector{shortClip, longClip} || nextRecipients != 1) {
        throw std::runtime_error("Replacing an animation listener disrupted event dispatch");
    }
}

}  // namespace XOS::Nerion::test
