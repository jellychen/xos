/**
 * @file dragon-gallery.h
 * @brief Stage the Khronos glass dragon in a native HDR material exhibit.
 */

#ifndef NXR_SAMPLES_DESKTOP_DRAGON_GALLERY_H
#define NXR_SAMPLES_DESKTOP_DRAGON_GALLERY_H

#include "nerion/asset/model/loader.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/light/point.h"
#include "nerion/scene/mesh.h"
#include "nerion/scene/scene.h"

#include <stdexcept>

namespace XOS::Nerion::sample {

/**
 * @brief Set up the amber dragon, a layered display base, and surrounding light fixtures.
 * @param scene Empty scene that will retain the imported model and exhibit geometry.
 * @param path Local Khronos DragonAttenuation GLB with its original thickness and transmission.
 * @return Elevated perspective camera framing the full display.
 */
[[nodiscard]] inline PerspectiveCamera ConfigureDragonGallery(
    Scene&                       scene,
    const std::filesystem::path& path) {
    // Retain the actual optical material while replacing the asset's comparison grid.
    const auto asset  = ModelLoader{}.Load(path);
    auto*      dragon = asset.scene_->GetObjectByName("Dragon");
    auto*      cloth  = asset.scene_->GetObjectByName("Cloth Backdrop");
    if (!dragon || !cloth || dragon->Children().size() != 1 || !asset.scene_->Remove(*cloth)) {
        throw std::runtime_error("The gallery expects the Khronos Dragon Attenuation scene");
    }
    dragon->position_.y_                        = 0.29f;
    dragon->Children().front()->receive_shadow_ = true;
    scene.Add(asset.scene_);

    // All blocks share the same geometry, including the repeated backdrop and stage layers.
    const auto cube = Geometry::Box();
    const auto box  = [&](const MeshStandardMaterial& material,
                         const Vec3&                 position,
                         const Vec3&                 size,
                         bool                        casts = true) {
        auto mesh             = std::make_shared<Mesh>(cube, material);
        mesh->position_       = position;
        mesh->scale_          = size;
        mesh->cast_shadow_    = casts;
        mesh->receive_shadow_ = true;
        scene.Add(std::move(mesh));
    };

    // The cooler wall and the warm display frame put complementary colors behind the glass.
    MeshStandardMaterial floor;
    floor.color_     = {0.025f, 0.033f, 0.041f, 1};
    floor.roughness_ = 0.38f;
    floor.clearcoat_ = 0.4f;
    box(floor, {0, -0.13f, 0}, {24, 0.25f, 20}, false);

    MeshStandardMaterial wall;
    wall.color_     = {0.019f, 0.034f, 0.045f, 1};
    wall.roughness_ = 0.76f;
    box(wall, {0, 3.0f, -3.15f}, {18, 6.4f, 0.2f}, false);
    MeshStandardMaterial rib = wall;
    rib.color_               = {0.031f, 0.059f, 0.069f, 1};
    rib.metalness_           = 0.37f;
    rib.roughness_           = 0.53f;
    for (int index = -16; index <= 16; ++index) {
        // Gaps between the ribs remain readable behind the dragon's refractive silhouette.
        box(rib, {index * 0.38f, 2.65f, -2.99f}, {0.23f, 5.35f, 0.17f}, false);
    }

    MeshStandardMaterial bronze;
    bronze.color_     = {0.45f, 0.217f, 0.068f, 1};
    bronze.metalness_ = 0.90f;
    bronze.roughness_ = 0.27f;
    MeshStandardMaterial basalt;
    basalt.color_     = {0.047f, 0.048f, 0.061f, 1};
    basalt.roughness_ = 0.45f;
    basalt.clearcoat_ = 0.28f;
    box(basalt, {0, 0.08f, -0.04f}, {4.65f, 0.17f, 2.15f});
    box(bronze, {0, 0.18f, -0.04f}, {4.52f, 0.032f, 2.04f});
    box(basalt, {0, 0.24f, -0.04f}, {4.40f, 0.10f, 1.97f});
    box(bronze, {-2.74f, 0.26f, -0.48f}, {0.79f, 0.53f, 0.77f});
    box(basalt, {2.71f, 0.19f, 0.03f}, {0.81f, 0.39f, 0.88f});

    // Reflective side pieces use one tessellated sphere with different PBR materials.
    const auto sphere = Geometry::Sphere(1.0f, 72, 40);
    const auto orb = [&](const MeshStandardMaterial& material, const Vec3& position, float size) {
        auto mesh       = std::make_shared<Mesh>(sphere, material);
        mesh->position_ = position;
        mesh->scale_.Set(size, size, size);
        mesh->cast_shadow_    = true;
        mesh->receive_shadow_ = true;
        scene.Add(std::move(mesh));
    };
    auto brushed       = bronze;
    brushed.roughness_ = 0.43f;
    orb(brushed, {-2.74f, 0.84f, -0.48f}, 0.31f);
    auto ceramic       = basalt;
    ceramic.color_     = {0.058f, 0.23f, 0.26f, 1};
    ceramic.roughness_ = 0.18f;
    ceramic.clearcoat_ = 0.85f;
    orb(ceramic, {2.71f, 0.72f, 0.03f}, 0.33f);

    // Visible wall fixtures provide localized highlights and a restrained bloom halo.
    MeshStandardMaterial cyan;
    cyan.color_              = {0.033f, 0.12f, 0.15f, 1};
    cyan.emissive_           = {0.04f, 0.58f, 0.74f, 1};
    cyan.emissive_intensity_ = 2.8f;
    auto warm                = cyan;
    warm.color_              = {0.17f, 0.08f, 0.023f, 1};
    warm.emissive_           = {1, 0.40f, 0.09f, 1};
    box(cyan, {-3.28f, 1.69f, -2.76f}, {0.045f, 3.36f, 0.08f}, false);
    box(cyan, {-3.42f, 1.59f, -2.76f}, {0.022f, 2.66f, 0.06f}, false);
    box(warm, {3.13f, 1.94f, -2.76f}, {0.052f, 3.87f, 0.08f}, false);
    box(warm, {3.26f, 1.86f, -2.76f}, {0.025f, 3.15f, 0.06f}, false);
    box(cyan, {0, 0.13f, 1.041f}, {3.97f, 0.016f, 0.023f}, false);

    // A soft key shapes the stage. The off-axis fills reveal the glass volume and dark ribs.
    const auto key = std::make_shared<DirectionalLight>(Color{1, 0.9f, 0.77f, 1}, 2.7f);
    key->position_.Set(-3.7f, 7.3f, 4.0f);
    key->cast_shadow_         = true;
    key->shadow_extent_       = 5.6f;
    key->shadow_source_angle_ = 0.036f;
    key->shadow_.far_plane_   = 22;
    key->shadow_.normal_bias_ = 0.006f;
    key->shadow_.radius_      = 3.4f;
    scene.Add(key);

    const auto rim = std::make_shared<DirectionalLight>(Color{0.22f, 0.67f, 1, 1}, 1.3f);
    rim->position_.Set(3.4f, 3.6f, -4.2f);
    scene.Add(rim);
    const auto pool = std::make_shared<PointLight>(Color{0.11f, 0.68f, 1, 1}, 18, 8);
    pool->position_.Set(-2.4f, 2.5f, -1.61f);
    scene.Add(pool);
    const auto accent = std::make_shared<PointLight>(Color{1, 0.41f, 0.13f, 1}, 22, 8);
    accent->position_.Set(2.55f, 2.6f, -1.32f);
    scene.Add(accent);

    scene.background_            = Color{0.011f, 0.020f, 0.029f, 1};
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 0.73f;
    scene.shadows_enabled_       = true;
    scene.shadow_map_size_       = 2048;
    scene.SetMsaaSamples(4);
    scene.SetPostEffects({PostEffect::UnrealBloom(0.27f, 0.36f, 0.92f)});

    PerspectiveCamera camera{35, 0.1f, 42};
    camera.position_.Set(3.2f, 2.65f, 8.25f);
    camera.LookAt(-0.05f, 1.23f, -0.27f);
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif
