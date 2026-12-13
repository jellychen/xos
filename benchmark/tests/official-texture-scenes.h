/**
 * @file official-texture-scenes.h
 * @brief Original TGA and UV transform examples rendered through the public texture API.
 */

#ifndef NXR_TESTS_OFFICIAL_TEXTURE_SCENES_H
#define NXR_TESTS_OFFICIAL_TEXTURE_SCENES_H

#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/view/scene-view.h"

#include <cmath>
#include <filesystem>
#include <numbers>

namespace XOS::Nerion::test {

/**
 * @brief Compare the stock texture pages with their original cameras and source images.
 * @param folder Three.js examples/textures directory.
 * @param rotation Select the animated UV transform or the paired TGA crates.
 * @param run Shared capture or timing loop.
 */
inline void WithTextureScene(const std::filesystem::path& folder, bool rotation, const auto& run) {
    Scene scene;
    scene.SetMsaaSamples(rotation ? 1 : 4);
    PerspectiveCamera camera{
        rotation ? 40.f : 45.f, rotation ? 1.f : 0.1f, rotation ? 1000.f : 100.f};
    TextureSampling sampling{.mipmap_ = TextureSampling::Mipmap::LINEAR};
    const SceneView view{scene, camera};
    if (rotation) {
        camera.position_.Set(10, 15, 25);
        camera.LookAt(0, 0, 0);
        sampling.wrap_u_ = sampling.wrap_v_ = TextureSampling::Wrap::REPEAT;
        const auto grid =
            Texture::Load(folder / "uv_grid_opengl.jpg", TextureColorSpace::SRGB, sampling);
        MeshBasicMaterial material;
        material.unlit_.alpha_mode_ = MeshBasicOptions::AlphaMode::OPAQUE_ALPHA;
        const auto cube             = scene.CreateChild<Mesh>(Geometry::Box(10, 10, 10), material);
        run(view, [&](unsigned frame) {
            /*
             * Rotate about the center of the top-down texture. The transform
             * wrapper retains the same image and sampler through all poses.
             */
            const float angle = std::numbers::pi_v<float> / 4 + (frame - 1) * 0.005f;
            const float c = std::cos(angle), s = std::sin(angle);
            cube->material_.map_ = Texture::WithCoordinates(
                grid,
                {
                    .offset_   = {0.5f - 0.125f * (c - s), 0.5f - 0.125f * (s + c)},
                    .scale_    = {                  0.25f,                   0.25f},
                    .rotation_ = angle
            });
            cube->material_.MarkNeedsUpdate();
        });
        return;
    }
    scene.CreateChild<AmbientLight>(Color{1, 1, 1, 1}, 1.5f);
    const auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2.5f);
    light->position_.Set(1, 1, 1);
    const auto cube = Geometry::Box();
    for (int side : {-1, 1}) {
        /*
         * Keep the two encodings on separate materials so a stale descriptor
         * or incorrect palette lookup affects one side of the same frame.
         */
        MeshPhongMaterial material;
        material.map_ = Texture::Load(
            folder / (side < 0 ? "crate_grey8.tga" : "crate_color8.tga"),
            TextureColorSpace::SRGB,
            sampling);
        scene.CreateChild<Mesh>(cube, material)->position_.x_ = float(side);
    }
    run(view, [&](unsigned frame) {
        const float angle = (frame - 1) * 0.0025f;
        camera.position_.Set(5 * std::sin(angle), 1, 5 * std::cos(angle));
        camera.LookAt(0, 0, 0);
    });
}

}  // namespace XOS::Nerion::test
#endif
