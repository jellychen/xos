/**
 * @file frosted-glass-scene.h
 * @brief Controlled rough-transmission fixture for native and Three.js captures.
 */

#ifndef NXR_SAMPLES_DESKTOP_FROSTED_GLASS_SCENE_H
#define NXR_SAMPLES_DESKTOP_FROSTED_GLASS_SCENE_H

#include "nerion/isolated.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"

#include <algorithm>
#include <array>

namespace XOS::Nerion::sample {

/**
 * @brief Make a front-facing plane with top-left texture coordinates as in NXR textures.
 */
[[nodiscard]] inline std::shared_ptr<const Geometry> GlassPlane(float width, float height) {
    const float    x = width * 0.5f;
    const float    y = height * 0.5f;
    constexpr Vec3 normal{0, 0, 1};
    return std::make_shared<const Geometry>(
        std::vector<Vertex>{
            { {-x, y, 0}, {0, 0}, normal},
            {{-x, -y, 0}, {0, 1}, normal},
            { {x, -y, 0}, {1, 1}, normal},
            {  {x, y, 0}, {1, 0}, normal}
    },
        std::vector<std::uint32_t>{0, 1, 3, 1, 2, 3});
}

/**
 * @brief Paint an opaque test chart and four glass panels, with specular disabled to isolate
 * transmission.
 */
[[nodiscard]] inline PerspectiveCamera ConfigureFrostedGlass(Scene& scene) {
    constexpr int edge = 64;
    Image         chart{
                {edge, edge},
                {}
    };
    chart.pixels_.reserve(edge * edge * 4);
    for (int y = 0; y < edge; ++y) {
        const int bandY = std::min(y, edge - 1 - y);
        for (int x = 0; x < edge; ++x) {
            const int stripe = (x / 8) % 2;
            const int check  = ((x / 4) + (bandY / 4)) % 2;
            chart.pixels_.push_back(static_cast<std::uint8_t>(40 + 150 * stripe + 35 * check));
            chart.pixels_.push_back(static_cast<std::uint8_t>(40 + 5 * bandY + 40 * stripe));
            chart.pixels_.push_back(static_cast<std::uint8_t>(220 - 90 * stripe - 60 * check));
            chart.pixels_.push_back(255);
        }
    }
    const auto texture =
        std::make_shared<const Texture>(std::move(chart), TextureColorSpace::LINEAR);
    auto background = std::make_shared<Mesh>(
        GlassPlane(9, 7),
        MeshBasicMaterial{
            {1, 1, 1, 1},
            texture
    });
    background->position_.z_ = -2;
    scene.Add(std::move(background));

    const auto           pane = GlassPlane(1.4f, 1.0f);
    constexpr std::array roughness{0.02f, 0.35f, 0.65f, 0.80f};
    constexpr std::array ior{1.5f, 1.5f, 1.5f, 1.18f};
    constexpr std::array thickness{0.35f, 0.35f, 0.5f, 0.65f};
    for (unsigned index = 0; index < roughness.size(); ++index) {
        MeshStandardMaterial glass;
        glass.roughness_          = roughness[index];
        glass.transmission_       = 1;
        glass.ior_                = ior[index];
        glass.thickness_          = thickness[index];
        glass.specular_intensity_ = 0;
        if (index >= 2) {
            glass.attenuation_distance_ = 1.25f;
            glass.attenuation_color_    = {0.55f, 0.8f, 1, 1};
        }
        auto panel = std::make_shared<Mesh>(pane, glass);
        panel->position_.Set(index % 2 == 0 ? -0.78f : 0.78f, index < 2 ? 0.56f : -0.56f, 0);
        if (index == 3) {
            panel->rotation_.y_ = 0.18f;
        }
        scene.Add(std::move(panel));
    }
    PerspectiveCamera camera{48, 0.1f, 50};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif
