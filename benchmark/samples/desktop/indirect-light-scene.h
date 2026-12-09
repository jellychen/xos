/**
 * @file indirect-light-scene.h
 * @brief Builds a native HDR fixture with diffuse color bleeding and opaque contacts.
 */

#ifndef NXR_SAMPLES_DESKTOP_INDIRECT_LIGHT_SCENE_H
#define NXR_SAMPLES_DESKTOP_INDIRECT_LIGHT_SCENE_H

#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"
#include "benchmark/samples/desktop/mirror-plate.h"

namespace XOS::Nerion::sample {

/**
 * @brief Add a lacquer floor, ceramic receivers and two colored luminous blocks.
 */
[[nodiscard]] inline PerspectiveCamera ConfigureIndirectLight(Scene& scene, float emission = 4) {
    scene.background_ = Color{0.012f, 0.015f, 0.022f, 1};
    const auto box    = Geometry::Box();
    const auto add =
        [&](const MeshStandardMaterial& material, const Vec3& position, const Vec3& size) {
            auto mesh             = std::make_shared<Mesh>(box, material);
            mesh->position_       = position;
            mesh->scale_          = size;
            mesh->cast_shadow_    = true;
            mesh->receive_shadow_ = true;
            scene.Add(std::move(mesh));
        };
    MeshStandardMaterial room;
    room.color_     = {0.43f, 0.45f, 0.49f, 1};
    room.roughness_ = 0.42f;
    add(room, {0, -0.06f, 0}, {6.8f, 0.12f, 4.9f});
    room.roughness_ = 0.86f;
    add(room, {0, 1.15f, -2.3f}, {6.8f, 2.3f, 0.14f});

    MeshStandardMaterial ceramic;
    ceramic.color_     = {0.64f, 0.65f, 0.67f, 1};
    ceramic.roughness_ = 0.68f;
    add(ceramic, {0.0f, 0.53f, -1.12f}, {0.91f, 1.06f, 0.8f});
    add(ceramic, {1.08f, 0.24f, 0.25f}, {0.71f, 0.48f, 0.77f});
    add(ceramic, {-0.83f, 0.14f, 0.57f}, {0.64f, 0.28f, 0.63f});

    MeshStandardMaterial panel;
    panel.color_              = {0.09f, 0.09f, 0.09f, 1};
    panel.roughness_          = 0.66f;
    panel.emissive_intensity_ = emission;
    panel.emissive_           = {1.0f, 0.055f, 0.008f, 1};
    add(panel, {-1.53f, 0.48f, -1.39f}, {1.08f, 0.96f, 0.30f});
    panel.emissive_ = {0.004f, 0.58f, 1.0f, 1};
    add(panel, {1.58f, 0.56f, -1.42f}, {0.98f, 1.12f, 0.30f});

    AddMirrorPlate(scene);

    const auto key = std::make_shared<DirectionalLight>(Color{1, 0.91f, 0.81f, 1}, 0.48f);
    key->position_.Set(-2.4f, 5.0f, 2.7f);
    key->cast_shadow_         = true;
    // Blender's 0.07-radian sun angle is the full apparent diameter.
    key->shadow_source_angle_ = 0.035f;
    // Keep the small plate's contact shadow well sampled without using the light's default far
    // plane.
    key->shadow_.far_plane_   = 20.0f;
    key->shadow_.radius_      = 3.0f;
    key->shadow_.normal_bias_ = 0.004f;
    scene.Add(key);
    scene.Add(std::make_shared<AmbientLight>(Color{0.75f, 0.84f, 1, 1}, 0.27f));
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 1024;
    // Provide a stable environment contribution to polished surfaces when a screen ray misses.
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 0.04f;
    PerspectiveCamera camera{43, 0.1f, 30};
    camera.position_.Set(1.05f, 2.68f, 5.65f);
    camera.LookAt(0, 0.60f, -0.48f);
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif
