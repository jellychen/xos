/**
 * @file dragon-scene.h
 * @brief Shared camera and lighting for the native glass dragon preview and image test.
 */

#ifndef NXR_SAMPLES_DESKTOP_DRAGON_SCENE_H
#define NXR_SAMPLES_DESKTOP_DRAGON_SCENE_H

#include "nerion/asset/gltf/gltf-loader.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/light/ambient.h"
#include "nerion/scene/light/directional.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::sample {

/**
 * @brief Load the Khronos Dragon Attenuation scene and configure its comparison camera.
 * @param scene Destination scene for the model and its lights.
 * @param path Path to the uncompressed DragonAttenuation.glb fixture.
 * @param glass Whether to retain the dragon's imported transmission.
 * @param stress Whether to add reflective objects and cast shadows.
 * @return Camera framing the dragon from the front at a slight angle.
 */
[[nodiscard]] inline PerspectiveCamera
ConfigureDragon(Scene& scene, const std::filesystem::path& path, bool glass, bool stress = false) {
    auto  asset  = GLTFLoader{}.Load(path);
    auto* dragon = asset.scene_->GetObjectByName("Dragon");
    if (!dragon || dragon->Children().size() != 1) {
        throw std::runtime_error("Dragon Attenuation is missing its expected geometry");
    }
    auto* mesh     = dynamic_cast<Mesh*>(dragon->Children().front().get());
    auto* material = mesh ? mesh->material_.Standard() : nullptr;
    if (!material || material->transmission_ != 1 || !material->thickness_map_ ||
        std::abs(material->thickness_ - 2.27f) > 0.001f ||
        std::abs(material->attenuation_distance_ - 0.155f) > 0.001f) {
        throw std::runtime_error("Dragon Attenuation is missing its imported volume parameters");
    }
    if (!glass) {
        material->transmission_ = 0;
    }
    const auto key = std::make_shared<DirectionalLight>(Color{1, 0.9f, 0.77f, 1}, 1.5f);
    key->position_.Set(2, 4, 5);
    if (stress) {
        auto* cloth = asset.scene_->GetObjectByName("Cloth Backdrop");
        if (!cloth || cloth->Children().size() != 1) {
            throw std::runtime_error("Dragon Attenuation is missing its textured cloth");
        }
        cloth->Children().front()->receive_shadow_ = true;
        mesh->receive_shadow_                      = true;
        scene.shadows_enabled_                     = true;
        key->cast_shadow_                          = true;
        key->shadow_extent_                        = 5;
        key->shadow_.far_plane_                    = 20;
        key->shadow_.bias_                         = -0.0003f;
        key->shadow_.normal_bias_                  = 0.01f;
        key->shadow_.radius_                       = 2;
        // Two roughness values let the same frame test sharp and diffuse IBL highlights.
        const auto addMetal =
            [&](float x, float y, float z, float radius, Color color, float roughness) {
                MeshStandardMaterial metal;
                metal.color_     = color;
                metal.metalness_ = 1;
                metal.roughness_ = roughness;
                auto sphere      = std::make_shared<Mesh>(Geometry::Sphere(radius, 48, 32), metal);
                sphere->position_.Set(x, y, z);
                sphere->cast_shadow_    = true;
                sphere->receive_shadow_ = true;
                scene.Add(std::move(sphere));
            };
        addMetal(-1.93f, -0.40f, 0.65f, 0.40f, {0.83f, 0.47f, 0.17f, 1}, 0.18f);
        addMetal(2.0f, -0.46f, 0.82f, 0.35f, {0.32f, 0.61f, 0.82f, 1}, 0.5f);
    }
    scene.Add(std::move(asset.scene_));
    scene.Add(key);
    const auto fill = std::make_shared<DirectionalLight>(Color{0.57f, 0.73f, 1, 1}, 0.55f);
    fill->position_.Set(-2, 3, 3);
    scene.Add(fill);
    scene.Add(std::make_shared<AmbientLight>(Color{0.72f, 0.81f, 1, 1}, 0.22f));
    PerspectiveCamera camera{37, 0.1f, 100};
    camera.position_.Set(0.45f, 1.0f, 6.6f);
    camera.LookAt(0, 0.45f, 0);
    return camera;
}

/**
 * @brief Linear clear color for the glass dragon fixture.
 */
inline constexpr Color dragonBackground{0.035f, 0.055f, 0.08f, 1};

}  // namespace XOS::Nerion::sample
#endif
