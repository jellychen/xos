/**
 * @file fxaa-scene.h
 * @brief Geometry with high-contrast edges in multiple directions for FXAA parity.
 */

#ifndef NXR_TESTS_FXAA_SCENE_H
#define NXR_TESTS_FXAA_SCENE_H

#include "nerion/isolated.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"

namespace XOS::Nerion::test {

/**
 * @brief Populate the shared triangle fixture with optional scene-linear highlights.
 */
inline void PopulateFxaaScene(Scene& scene, float intensity = 1) {
    const auto triangle = [&](Vec3 a, Vec3 b, Vec3 c, Color color) {
        auto geometry = std::make_shared<const Geometry>(std::vector<Vertex>{
            {a, {}, {}, {}, 0},
            {b, {}, {}, {}, 0},
            {c, {}, {}, {}, 0}
        });
        color.r_ *= intensity;
        color.g_ *= intensity;
        color.b_ *= intensity;
        scene.Add(std::make_shared<Mesh>(std::move(geometry), MeshBasicMaterial{color}));
    };
    triangle({-1.72f, -1.30f, 0}, {1.74f, -0.63f, 0}, {-1.08f, 1.41f, 0}, {0.94f, 0.82f, 0.35f, 1});
    triangle(
        {-1.56f, -0.42f, 0.2f},
        {1.39f, -1.14f, 0.2f},
        {0.88f, 1.26f, 0.2f},
        {0.15f, 0.62f, 0.97f, 1});
    triangle(
        {0.48f, 0.61f, 0.4f}, {1.42f, 0.62f, 0.4f}, {1.39f, 1.34f, 0.4f}, {0.97f, 0.19f, 0.1f, 1});
    scene.background_ = Color{0.035f, 0.055f, 0.08f, 1};
}

}  // namespace XOS::Nerion::test
#endif
