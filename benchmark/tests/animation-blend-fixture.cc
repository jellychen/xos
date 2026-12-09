/**
 * @file animation-blend-fixture.cc
 * @brief Verify bone and Morph blending and compare their combined GPU deformation.
 */

#include "animation-blend-fixture.h"
#include "animation-warp-fixture.h"
#include "nerion/animation/mixer.h"
#include "nerion/asset/model/loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"
#include "nerion/view/scene-view.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Reject an unexpectedly sampled scene property.
 * @param actual Value produced by the mixer.
 * @param expected Analytic blend of the authored keys and original value.
 */
void ExpectSample(float actual, float expected) {
    if (!(std::abs(actual - expected) < 1e-6f)) {
        throw std::runtime_error("Animation mixer did not produce the expected weighted sample");
    }
}

/**
 * @brief Exercise full owner restoration for the sparse targets used by FBX channels.
 */
void VerifySparseBlend() {
    const auto weights = std::make_shared<MorphWeights>(3);
    weights->Set(std::array{0.2f, 0.3f, 0.4f});
    const auto clip = [&](std::vector<std::size_t> indices, std::vector<float> values) {
        auto source = std::make_shared<AnimationClip>();
        source->tracks_.push_back({
            .property_ = AnimationTrack::Property::MORPH_WEIGHTS,
            .times_ = {0},
            .morph_ = weights,
            .weight_keys_ = std::move(values),
            .morph_indices_ = std::move(indices)});
        return source;
    };
    AnimationMixer mixer;
    const auto a = mixer.ClipAction(clip({0}, {0.8f}));
    const auto b = mixer.ClipAction(clip({1, 0}, {1, 0}));
    a.SetEffectiveWeight(0.5f).Play();
    b.SetEffectiveWeight(0.5f).PlayTogether();
    weights->Set(2, 0.6f);
    mixer.Update(0.125);
    ExpectSample(weights->Values()[0], 0.4f);
    ExpectSample(weights->Values()[1], 0.65f);
    ExpectSample(weights->Values()[2], 0.6f);
    b.Stop();
    ExpectSample(weights->Values()[0], 0.5f);
    ExpectSample(weights->Values()[1], 0.3f);
    a.Stop();
    ExpectSample(weights->Values()[0], 0.2f);
    ExpectSample(weights->Values()[2], 0.6f);

    // Reject a bad second track after binding the first, then capture a new baseline on retry.
    const auto invalid = clip({0}, {1});
    invalid->tracks_.push_back(clip({3}, {1})->tracks_.front());
    bool rejected = false;
    try {
        mixer.ClipAction(invalid).Play();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected) {
        throw std::runtime_error("Animation mixer accepted a sparse index outside the mesh");
    }
    weights->Set(0, 0.1f);
    a.Play().Stop();
    ExpectSample(weights->Values()[0], 0.1f);
}

/**
 * @brief Verify cubic Morph reference conversion and noncommuting rotation deltas.
 */
void VerifyAdditiveReference() {
    const auto weights = std::make_shared<MorphWeights>(3);
    weights->Set(std::array{0.2f, 0.3f, 0.4f});
    const AnimationClip authored{
        .duration_ = 1,
        .tracks_ = {{
            .property_ = AnimationTrack::Property::MORPH_WEIGHTS,
            .interpolation_ = AnimationTrack::Interpolation::CUBIC_SPLINE,
            .times_ = {0, 1},
            .morph_ = weights,
            .weight_keys_ = {0, 0.1f, 0.4f, -0.4f, 0.9f, 0},
            .morph_indices_ = {2}}}
    };
    const AnimationClip rest{
        .duration_ = 1,
        .tracks_ = {{
            .property_ = AnimationTrack::Property::MORPH_WEIGHTS,
            .times_ = {0, 1},
            .morph_ = weights,
            .weight_keys_ = {0.2f, 0.6f},
            .morph_indices_ = {2}}}
    };
    AnimationMixer mixer;
    const auto layer = mixer.ClipAction(MakeClipAdditive(authored, 0.5f, &rest));
    layer.SetEffectiveWeight(0.5f).Play();
    weights->Set(1, 0.35f);
    mixer.SetTime(0.5);
    // The cubic curve samples 0.6 and the linear reference samples 0.4.
    ExpectSample(weights->Values()[2], 0.5f);
    ExpectSample(weights->Values()[1], 0.35f);
    layer.Stop();
    ExpectSample(weights->Values()[2], 0.4f);
    ExpectSample(authored.tracks_.front().weight_keys_[1], 0.1f);

    const float halfTurn = std::sqrt(0.5f);
    const auto  node     = std::make_shared<Object3D>();
    node->quaternion_   = std::array{halfTurn, 0.0f, 0.0f, halfTurn};
    auto rotation       = std::make_shared<AnimationClip>();
    rotation->tracks_.push_back({
        .node_     = node,
        .property_ = AnimationTrack::Property::ROTATION,
        .times_    = {0},
        .keys_     = {{{0, 0, halfTurn, halfTurn}}}});
    rotation->blend_mode_ = AnimationBlendMode::ADDITIVE;
    const auto spin = mixer.ClipAction(rotation);
    spin.Play();
    // Multiplying the base X rotation by the local Z delta produces a negative Y component.
    ExpectSample(node->quaternion_.value()[1], -0.5f);
    spin.Stop();
    ExpectSample(node->quaternion_.value()[0], halfTurn);
    ExpectSample(node->quaternion_.value()[1], 0);
}

}  // namespace

/**
 * @brief Capture normal or additive layers on a common scene timeline.
 * @param renderer Backend used to sample the mesh while the joint and Morph target both move.
 * @param additive True for the incremental transform and Morph sequence.
 * @return Four posed images for independent browser comparison.
 */
std::array<Image, 4> CaptureAnimationBlend(Isolated& renderer, bool additive) {
    VerifySparseBlend();
    VerifyAnimationWarp();
    VerifyAnimationLoops();
    VerifyAnimationEvents();
    const auto asset = ModelLoader{}.Load(
        std::filesystem::path{NXR_TEXTURE_FIXTURES} / "gltf-animation-blend.gltf");
    const auto meshes = asset.MorphMeshes();
    const auto* joint = asset.scene_->GetObjectByName("Joint");
    if (meshes.size() != 1 || !meshes.front()->skin_ || !joint || asset.animations_.size() != 2) {
        throw std::runtime_error("Animation blend fixture is missing its joint or Morph state");
    }
    const auto& influences = meshes.front()->GetMorphWeights();
    Scene scene;
    scene.Add(asset.scene_);
    OrthographicCamera camera{-2, 2, 1.5f, -1.5f, 0.1f, 16};
    camera.position_.z_ = 4;
    // Offset the additive fixture by 3/16 pixel to keep its 90-degree silhouette off sample ties.
    camera.position_.y_ = additive ? 1.0f / 256 : 0;
    camera.LookAt(0, camera.position_.y_, 0);
    const SceneView view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetClearColor({16 / 255.0f, 24 / 255.0f, 32 / 255.0f, 1});
    const auto capture = [&] { return renderer.RenderToImage(view, {192, 144}); };

    AnimationMixer mixer;
    const auto idle  = mixer.ClipAction(asset.animations_[0]);
    std::array<Image, 4> frames;
    if (additive) {
        VerifyAdditiveReference();
        // Keep the source asset playable as an absolute clip while the derived layer adds deltas.
        const auto overlay = mixer.ClipAction(MakeClipAdditive(*asset.animations_[1]));
        idle.SetEffectiveWeight(0.5f).Play();
        overlay.SetEffectiveWeight(0.5f).PlayTogether();
        mixer.SetTime(0.5);
        ExpectSample(joint->position_.x_, -0.171875f);
        ExpectSample(joint->scale_.x_, 0.96875f);
        ExpectSample(influences->Values()[0], 0.15625f);
        ExpectSample(joint->quaternion_.value()[2], std::sin(std::numbers::pi_v<float> / 16));
        frames[0] = capture();

        // Additive weights above one extrapolate the delta without consuming normal pose weight.
        overlay.SetEffectiveWeight(1.5f);
        mixer.SetTime(1);
        ExpectSample(joint->position_.x_, 0.09375f);
        ExpectSample(influences->Values()[0], 0.0625f);
        frames[1] = capture();
        idle.Stop();
        ExpectSample(joint->position_.x_, 0.28125f);
        ExpectSample(joint->scale_.x_, 0.8125f);
        frames[2] = capture();

        overlay.Stop();
        ExpectSample(joint->position_.x_, 0);
        ExpectSample(joint->scale_.x_, 1);
        ExpectSample(influences->Values()[0], 0.25f);
        if (joint->quaternion_ || asset.animations_[1]->blend_mode_ != AnimationBlendMode::NORMAL) {
            throw std::runtime_error("Additive playback changed the source clip or rest pose");
        }
        frames[3] = capture();
        std::cout << "Additive skeletal animation, Morph and rest restoration passed\n";
        return frames;
    }

    const auto reach = mixer.ClipAction(asset.animations_[1]);
    idle.Play();
    mixer.SetTime(0.5);
    frames[0] = capture();

    // Set the weight through a second handle to the same action. Both layers start at zero.
    mixer.ClipAction(asset.animations_[0]).SetEffectiveWeight(0.25f).Play();
    reach.SetEffectiveWeight(0.25f).PlayTogether();
    mixer.SetTime(0.5);
    ExpectSample(joint->position_.x_, -0.0546875f);
    ExpectSample(joint->scale_.x_, 1.046875f);
    ExpectSample(influences->Values()[0], 0.390625f);
    frames[1] = capture();

    // The incoming action starts half a second after the outgoing clip. Test both native clocks.
    idle.SetEffectiveWeight(1).Play();
    reach.SetEffectiveWeight(1);
    mixer.SetTime(0.5);
    idle.CrossFadeTo(reach, 1);
    mixer.Update(0.5);
    ExpectSample(influences->Values()[0], 0.59375f);
    frames[2] = capture();
    mixer.Update(0.5);
    ExpectSample(influences->Values()[0], 0.875f);
    frames[3] = capture();
    mixer.SetTime(1);
    if (capture().pixels_ != frames[2].pixels_) {
        throw std::runtime_error("Seeking through a crossfade changed its clip-local phases");
    }
    mixer.SetTime(1.5);
    idle.Stop();
    reach.Stop();
    ExpectSample(joint->position_.x_, 0);
    ExpectSample(joint->scale_.x_, 1);
    ExpectSample(influences->Values()[0], 0.25f);
    if (joint->quaternion_) {
        throw std::runtime_error("Stopping a joint animation did not restore its Euler pose");
    }
    std::cout << "Weighted animation, crossfade, skeletal Morph and rest restoration passed\n";
    return frames;
}

}  // namespace XOS::Nerion::test
