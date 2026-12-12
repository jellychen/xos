/**
 * @file official-horse.cc
 * @brief Sample the stock Horse animation and camera orbit at fixed 60 Hz ticks.
 */

#include "official-horse.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/scene.h"

#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Apply the original object's scale, direct lights and time-remapped morph clip.
 * @param asset Official Horse.glb source.
 * @param run Invoked with the loaded View and a callable accepting the next one-based tick.
 * @return Capture or timing result returned by run.
 */
auto WithHorse(const std::filesystem::path& asset, const auto& run) {
    const auto model = ModelLoader{}.Load(asset);
    if (!model.scene_ || model.scene_->Children().empty() || model.animations_.empty()) {
        throw std::runtime_error("Expected the stock Horse.glb morph clip and mesh");
    }
    const auto linear = [](double byte) {
        return static_cast<float>(std::pow((byte / 255.0 + 0.055) / 1.055, 2.4));
    };
    const float light = linear(239);
    const float sky   = linear(240);
    Scene scene;
    scene.background_ = Color{sky, sky, sky, 1};
    model.scene_->Children().front()->scale_.Set(1.5f, 1.5f, 1.5f);
    scene.Add(model.scene_);
    scene.CreateChild<DirectionalLight>(Color{light, light, 1, 1}, 5)->position_.Set(1, 1, 1);
    scene.CreateChild<DirectionalLight>(Color{1, light, light, 1}, 5)->position_.Set(-1, -1, -1);

    // The original action maps its full clip to a one-second repeat.
    AnimationMixer mixer;
    const auto& clip = model.animations_.front();
    mixer.ClipAction(clip).Play();
    PerspectiveCamera camera{50, 1, 10000};
    const SceneView   view{scene, camera};
    return run(view, [&](unsigned frame) {
        const auto angle = frame * std::numbers::pi / 1800.0;
        camera.position_.Set(
            static_cast<float>(600 * std::sin(angle)), 300,
            static_cast<float>(600 * std::cos(angle)));
        camera.LookAt(0, 150, 0);
        mixer.SetTime(frame * (clip->duration_ / 60.0));
    });
}

}  // namespace

/**
 * @brief Render the official horse animation with its original single-sample framebuffer.
 * @param renderer Device used to read back the selected frames.
 * @param asset Path to Horse.glb.
 * @return RGB comparison sheet in frame order.
 */
Image CaptureOfficialHorse(Isolated& renderer, const std::filesystem::path& asset) {
    return WithHorse(asset, [&](const SceneView& view, const auto& pose) {
        return CaptureOfficialFrames(
            renderer, view, pose, kOfficialCaptureFrames, OutputTransform::DisplaySrgb(), true);
    });
}

/**
 * @brief Time the same pose sequence with no image readback.
 * @param options Native rendering backend and driver settings.
 * @param asset Path to Horse.glb.
 */
void BenchmarkOfficialHorse(const IsolatedOptions& options, const std::filesystem::path& asset) {
    WithHorse(asset, [&](const SceneView& view, const auto& pose) {
        BenchmarkOfficialFrames(options, view, pose, OutputTransform::DisplaySrgb(), {}, true);
    });
}

}  // namespace XOS::Nerion::test
