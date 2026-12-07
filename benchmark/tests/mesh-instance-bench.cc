/**
 * @file mesh-instance-bench.cc
 * @brief Validate texture, winding, cutout and blend behavior with native triangle instances.
 */

#include "mesh-instance-bench.h"
#include "nerion/isolated.h"
#include "nerion/renderable/instanced-mesh.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace XOS::Nerion::test {

/**
 * @brief Render matched instance arrays and separate meshes with the same texture and lighting.
 * @param renderer Native target used for both versions of the scene.
 * @param measure Whether to time alternating renders after the two paths are warm.
 */
void VerifyMeshBatches(Isolated& renderer, bool measure) {
    constexpr unsigned  kSide = 12;
    constexpr unsigned  kGrid = kSide * kSide;
    constexpr PixelSize kSize{600, 304};
    const auto          plane    = Geometry::Plane(0.76f, 0.76f);
    const auto          geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>(plane->Vertices().begin(), plane->Vertices().end()),
        std::vector<std::uint32_t>(plane->Indices().begin(), plane->Indices().end()),
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::vector<Color>(plane->Vertices().size(), Color{1, .5f, 1, 1}));
    // Nearest filtering makes mask boundaries explicit. The same texture drives both shader
    // families.
    auto image = Image{
        {2, 2},
        {224, 65, 44, 255, 38, 171, 186, 0, 38, 171, 186, 255, 224, 65, 44, 255}
    };
    TextureSampling sampling;
    sampling.magnification_ = sampling.minification_ = TextureSampling::Filter::NEAREST;
    const auto texture =
        std::make_shared<const Texture>(std::move(image), TextureColorSpace::SRGB, sampling);
    MeshBasicMaterial basic;
    basic.map_                 = texture;
    basic.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
    basic.unlit_.double_sided_ = false;
    MeshStandardMaterial standard;
    standard.map_          = texture;
    standard.alpha_test_   = .45f;
    standard.double_sided_ = false;
    MeshBasicMaterial blend;
    blend.opacity_ = .5f;

    Scene      separate;
    Scene      batched;
    const auto add = [&](const MeshMaterial& material, std::size_t count, float xShift) {
        auto instances = std::make_shared<InstancedMesh>(geometry, material, count);
        for (std::size_t index = 0; index < count; ++index) {
            auto       matrix = instances->GetMatrixAt(index);
            const bool grid   = count == kGrid;
            // Half the grid uses reflected X, requiring a separate front winding for native draws.
            matrix[0]       = grid && index >= kGrid / 2 ? -1.0f : 1.0f;
            matrix[12]      = grid ? float(index % kSide) - 5.5f + xShift : 0.15f;
            matrix[13]      = grid ? float(index / kSide) - 5.5f : 0.15f;
            matrix[14]      = grid ? 0.0f : index == 0 ? .45f : .10f;
            const Vec3 tint = index % 2 ? Vec3{1, .5f, .5f} : Vec3{.5f, 1, 1};
            instances->SetMatrixAt(index, matrix);
            instances->SetColorAt(index, tint);
            auto individual     = std::make_shared<Mesh>(geometry, material);
            individual->matrix_ = matrix;
            individual->material_.color_.r_ *= tint.x_;
            individual->material_.color_.g_ *= tint.y_;
            individual->material_.color_.b_ *= tint.z_;
            separate.Add(std::move(individual));
        }
        batched.Add(std::move(instances));
    };
    add(basic, kGrid, -6);
    add(standard, kGrid, 6);
    add(blend, 2, 0);
    for (auto* scene : {&batched, &separate}) {
        auto key = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 1.1f);
        key->position_.Set(0, .6f, 5);
        scene->Add(key);
    }
    OrthographicCamera camera{-12.5f, 12.5f, 6.3f, -6.3f, .1f, 20};
    camera.position_.Set(0, 0, 5);
    camera.LookAt(0, 0, 0);
    const SceneView instanceView{batched, camera};
    const SceneView singleView{separate, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({.1f, .125f, .15f, 1});
    const auto reference = renderer.RenderToImage(singleView, kSize);
    const auto rendered  = renderer.RenderToImage(instanceView, kSize);
    const auto stats     = renderer.LastMeshInstanceStats();
    if (rendered.pixels_ != reference.pixels_ || stats.placements_ != 2 * kGrid + 2 ||
        stats.draw_calls_ >= stats.placements_ || stats.draw_calls_ < 6) {
        throw std::runtime_error("Native instance batching changed the grid or its draw coverage");
    }
    std::cout << "Native mesh grid " << stats.placements_ << " placements in " << stats.draw_calls_
              << " draw calls, exact RGBA against separate meshes\n";
    if (!measure) {
        return;
    }
    // Alternate the warmed paths so timing includes their native recording and the same readback.
    using Clock                                          = std::chrono::steady_clock;
    constexpr std::size_t                       kSamples = 20;
    std::array<std::array<double, kSamples>, 2> times{};
    const std::array<const SceneView*, 2>       views{&singleView, &instanceView};
    for (std::size_t sample = 0; sample < kSamples; ++sample) {
        for (std::size_t lane = 0; lane < views.size(); ++lane) {
            const auto start = Clock::now();
            static_cast<void>(renderer.RenderToImage(*views[lane], kSize));
            times[lane][sample] =
                std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
    }
    for (auto& lane : times) {
        std::ranges::sort(lane);
    }
    std::cout << "Native mesh grid " << kSize.width_ << 'x' << kSize.height_
              << " render + readback p50 " << times[0][kSamples / 2] << " ms separate, "
              << times[1][kSamples / 2] << " ms instanced, " << kSamples << " samples per mode\n";
}

}  // namespace XOS::Nerion::test
