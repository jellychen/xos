/**
 * @file scene.h
 * @brief Builds the same Michelle scene for desktop, mobile and UI samples.
 */

#ifndef NXR_BENCHMARK_SAMBA_SCENE_H
#define NXR_BENCHMARK_SAMBA_SCENE_H

#include "../../../components/nerion/animation/mixer.h"
#include "../../../components/nerion/asset/gltf/gltf-loader.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/scene.h"
#include "../../../components/nerion/scene/light/ambient.h"
#include "../../../components/nerion/scene/light/directional.h"

#include <algorithm>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace XOS::Nerion::sample {

/**
 * @brief Add Michelle, start SambaDance and configure the camera and studio lighting.
 * @param scene Scene retaining the model and the lights.
 * @param mixer Mixer that advances the imported animation.
 * @param path Michelle GLB containing its named clip.
 * @param duration Optional destination for the imported clip duration in seconds.
 * @return Camera framing the complete skeleton.
 * @throws std::invalid_argument When the expected animation is missing.
 */
[[nodiscard]] inline PerspectiveCamera ConfigureSamba(
    Scene&                       scene,
    AnimationMixer&              mixer,
    const std::filesystem::path& path,
    double*                      duration = nullptr) {
    const auto asset = GLTFLoader{}.Load(path);
    const auto clip  = std::ranges::find_if(
        asset.animations_, [](const auto& candidate) { return candidate->name_ == "SambaDance"; });
    if (clip == asset.animations_.end()) {
        throw std::invalid_argument("The showcase requires Michelle with its SambaDance clip");
    }
    if (duration) {
        *duration = (*clip)->duration_;
    }
    scene.Add(asset.scene_);
    mixer.ClipAction(*clip).Play();
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 1.2f;
    const auto key = std::make_shared<DirectionalLight>(Color{1, 0.9f, 0.8f, 1}, 2.8f);
    key->position_.Set(2, 4, 5);
    scene.Add(key);
    const auto fill = std::make_shared<DirectionalLight>(Color{0.57f, 0.73f, 1, 1}, 0.85f);
    fill->position_.Set(-2, 3, 3);
    scene.Add(fill);
    scene.Add(std::make_shared<AmbientLight>(Color{0.72f, 0.81f, 1, 1}, 0.6f));
    PerspectiveCamera camera{38, 0.1f, 50};
    camera.position_.Set(0.65f, 1.3f, 3.05f);
    camera.LookAt(0, 0.86f, 0);
    return camera;
}

}

#endif
