/**
 * @file material-light-room.h
 * @brief Capture a shared Blender material and lighting fixture from its exported GLB camera.
 */

#ifndef NXR_BENCHMARK_MATERIAL_LIGHT_ROOM_H
#define NXR_BENCHMARK_MATERIAL_LIGHT_ROOM_H

#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/light/rect-area.h"
#include "../../components/nerion/scene/light/spot.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <filesystem>
#include <stdexcept>

namespace XOS::Nerion::test {

/**
 * @brief Restore the fixture's shadow settings and the rectangular lamp carried by a glTF spot.
 * @param node Imported subtree in the shared Blender coordinate frame.
 */
inline void ConfigureReferenceLights(Object3D& node) {
    LightShadow* shadow = nullptr;
    if (auto* sun = dynamic_cast<DirectionalLight*>(&node)) {
        // Blender specifies the full apparent angle of the sun.
        sun->shadow_source_angle_ = 0.035f;
        shadow = &sun->shadow_;
    } else if (auto* point = dynamic_cast<PointLight*>(&node)) {
        shadow = &point->shadow_;
    } else if (auto* spot = dynamic_cast<SpotLight*>(&node)) {
        if (spot->name_ == "Reference rectangle 2x1 carrier") {
            // COMPAT exports point intensity as power / (4*pi). A Lambertian rectangle
            // emits pi * area * radiance, so the recovered radiance here is 4*I/2.
            /*
             * Carry the original lamp's visibility through the same scene
             * and mesh shadow settings as every other light in the room.
             */
            const auto area =
                spot->CreateChild<RectAreaLight>(spot->color_, 2.0f * spot->intensity_, 2, 1);
            area->cast_shadow_ = true;
            spot->intensity_ = 0;
        } else {
            shadow = &spot->shadow_;
        }
    } else if (dynamic_cast<Mesh*>(&node)) {
        node.cast_shadow_ = node.receive_shadow_ = true;
    }
    if (shadow) {
        node.cast_shadow_    = true;
        shadow->far_plane_   = 20;
        // A small receiver bias also covers the depth difference between neighboring PCF taps
        // on tilted surfaces. The world-space normal offset alone can leave shadow-map acne.
        shadow->bias_        = -0.0003f;
        shadow->normal_bias_ = 0.003f;
        shadow->radius_      = 3;
    }

    // The exported hierarchy carries each light pose, including the local negative-Z emission axis.
    for (const auto& child : node.Children()) {
        ConfigureReferenceLights(*child);
    }
}

/**
 * @brief Load the shared fixture, resolve its lamp policy and select its authored camera.
 * @param scene Destination that owns the imported model, including the camera mount.
 * @param path GLB emitted by material-light-reference.py.
 * @param shadows Enable the shadow maps, or bypass them for a controlled comparison.
 * @param highQuality Select the preset before binding the shared scene.
 * @return Camera shared by image capture and timing at the same resolution.
 */
[[nodiscard]] inline std::shared_ptr<Camera> LoadMaterialLightRoom(
    Scene& scene, const std::filesystem::path& path, bool shadows, bool highQuality = true) {
    const auto asset = ModelLoader{}.Load(path);
    if (!asset.scene_ || asset.cameras_.size() != 1) {
        throw std::runtime_error("The material-light fixture requires one exported camera");
    }
    scene.shadows_enabled_ = shadows;
    scene.shadow_map_size_ = 1024;
    scene.background_      = Color{0, 0, 0, 1};
    scene.SetHighQualityRendering(highQuality);
    ConfigureReferenceLights(*asset.scene_);
    scene.Add(asset.scene_);
    return asset.cameras_.front();
}

}  // namespace XOS::Nerion::test
#endif
