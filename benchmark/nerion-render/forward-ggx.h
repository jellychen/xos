/**
 * @file forward-ggx.h
 * @brief Share the direct-light fixture and linear RGB references across raster devices.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_FORWARD_GGX_H
#define NXR_BENCHMARK_NERION_RENDER_FORWARD_GGX_H

#include "../../components/nerion-render/render.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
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

/**
 * @brief Edit a reflection through the transformed horizon of a directional light.
 * @tparam Target Raster device supporting linear readback and pipeline counters.
 * @param renderer Shared 48 by 32 target configured for linear output.
 * @throws std::runtime_error If the highlight is clipped or the edits rebuild a pipeline.
 */
template <class Target>
void CheckGgxHorizon(Target& renderer) {
    /*
     * The camera and sun look along the same axis. A flat, inclined mesh
     * isolates the projected cosine without derivatives or indirect light.
     */
    Scene scene;
    scene.SetHighQualityRendering();
    scene.SetSsaa({.samples_ = 1});
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    scene.SetScreenSpaceAmbientOcclusion(std::nullopt);
    scene.SetScreenSpaceReflections(std::nullopt);
    scene.shadows_enabled_ = false;
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1}, 96)->position_.Set(0, 0, 1);
    OrthographicCamera camera{-0.5f, 0.5f, 0.5f, -0.5f};
    camera.position_.Set(0, 0, 4);
    constexpr float kCosine = 0.39f;
    const float     sine    = std::sqrt(1.f - kCosine * kCosine);
    const auto      plane   = std::make_shared<PlaneGeometry>(1, 1);
    for (auto& vertex : plane->EditVertices()) {
        vertex.position_.z_ = -vertex.position_.x_ * sine / kCosine;
        vertex.normal_.Set(sine, 0, kCosine);
    }
    plane->MarkNeedsUpdate();

    /*
     * Reuse the authoring pool as roughness moves the light from below
     * the horizon, through the transition and back to the initial state.
     * EEVEE 5.1.2, high precision normals, one sample, linear RGB8.
     */
    ShaderGraph graph;
    const auto  width = graph.Multiply(graph.LightPath(), 0.72f);
    const auto  lobe  = graph.GlossyNode({1, 1, 1}, width);
    const auto  mesh  = scene.CreateChild<Mesh>(plane, graph.Compile(lobe));
    const auto  check = [&](float value, int expected) {
        graph.Set(width, "b", value);
        mesh->SetMaterial(graph.Compile(lobe));
        const auto    frame   = renderer.RenderToImage(scene, camera);
        constexpr int kCenter = 4 * (16 * 48 + 24);
        for (int channel = 0; channel < 3; ++channel) {
            const int actual = frame.pixels_.at(kCenter + channel);
            if (std::abs(actual - expected) > 1) {
                throw std::runtime_error(
                    "GGX horizon at roughness " + std::to_string(value) + " expected " +
                    std::to_string(expected) + " got " + std::to_string(actual));
            }
        }
    };
    check(0.72f, 0);
    const auto warm = renderer.ForwardPipelineBuildCount();
    check(0.75f, 24);
    check(0.77f, 149);
    check(0.72f, 0);
    if (renderer.ForwardPipelineBuildCount() != warm) {
        throw std::runtime_error("Moving the GGX highlight recompiled the pipeline");
    }
}

}  // namespace XOS::Nerion::Test

#endif
