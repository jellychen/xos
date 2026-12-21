/**
 * @file forward-ggx.h
 * @brief Share the direct-light fixture and linear RGB references across raster devices.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_FORWARD_GGX_H
#define NXR_BENCHMARK_NERION_RENDER_FORWARD_GGX_H

#include "../../components/nerion-render/render.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace XOS::Nerion::Test {

/**
 * @brief Submit the same four material bands before and after a scattering edit.
 * @param render Synchronous observer of the scene, camera, reference RGB bytes and order.
 * @throws std::exception For graph compilation or device validation failures.
 */
template <class Render>
void ProbeForwardGgx(Render&& render) {
    /*
     * Third sample of the material audit. A flat background must remain
     * distinct from an illuminating environment behind the glass band.
     */
    Scene scene;
    scene.SetHighQualityRendering();
    scene.SetSsaa({.samples_ = 1});
    scene.background_ = Color{0.07f, 0.11f, 0.15f, 1};
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 2)->position_.Set(0.5f, 0.35f, 1);
    OrthographicCamera camera{-2, 2, 2, -2};
    camera.position_.Set(0, 0, 4);

    /*
     * Use one pool for all four snapshots. The first three roots carry a
     * distribution property. Diffuse stays unchanged as a control.
     */
    ShaderGraph      graph;
    const Color      tint{0.8f, 0.65f, 0.12f};
    const auto       plane = std::make_shared<PlaneGeometry>(1, 1);
    const std::array roots{
        graph.Add(NodeKind::GLASS, {{"color", tint}, {"roughness", 0.8f}, {"ior", 1.5f}}
         ),
        graph.Add(NodeKind::GLOSSY, {{"color", tint}, {"roughness", 0.8f}}
         ),
        graph.Add(
            NodeKind::PRINCIPLED,
            {{"baseColor", tint}, {"roughness", 0.8f}, {"metalness", 0.65f}}
         )
    };
    std::array<std::shared_ptr<Mesh>, 3> meshes;
    for (std::size_t i = 0; i < roots.size(); ++i) {
        meshes[i] = scene.CreateChild<Mesh>(plane, graph.Compile(roots[i]));
        meshes[i]->position_.Set(static_cast<float>(i) - 1.5f, 0, 0);
    }
    scene.CreateChild<Mesh>(plane, graph.Diffuse(tint, 0.8f))->position_.Set(1.5f, 0, 0);

    /*
     * EEVEE 5.1.2, one sample, linear RGB8. The second reference changes
     * only the distribution, keeping the same camera, geometry and sun.
     */
    constexpr std::array<std::uint8_t, 12> kMulti{3, 2, 0, 99, 73, 10, 104, 80, 14, 111, 90, 17};
    constexpr std::array<std::uint8_t, 12> kSingle{3, 2, 0, 64, 52, 9, 80, 65, 13, 111, 90, 17};
    render(scene, camera, kMulti, true);
    for (std::size_t i = 0; i < roots.size(); ++i) {
        graph.SetProperty(roots[i], "distribution", std::string{"GGX"});
        meshes[i]->SetMaterial(graph.Compile(roots[i]));
    }
    render(scene, camera, kSingle, false);
}

}  // namespace XOS::Nerion::Test

#endif
