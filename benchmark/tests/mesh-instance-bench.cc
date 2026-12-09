/**
 * @file mesh-instance-bench.cc
 * @brief Validate texture, winding, cutout and blend behavior with native triangle instances.
 */

#include "mesh-instance-bench.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/compositor/compositor.h"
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
 * @brief Verify that material identities and uniforms do not become native pipeline keys.
 * @param options Backend and context configuration for this standalone test.
 */
void VerifyPbrPipelineReuse(const IsolatedOptions& options) {
    constexpr PixelSize kSize{96, 64};
    Scene               scene;
    auto                light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 1.5f);
    light->position_.Set(1, 2, 4);
    OrthographicCamera camera{-4, 4, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView    view{scene, camera};
    Detail::Compositor compositor;
    const auto         device  = Detail::MakeDevice(options);
    const auto         capture = [&] {
        const auto& frame = compositor.Build(view, kSize, 1, {0.05f, 0.05f, 0.05f, 1});
        auto        image = device->Readback(frame);
        compositor.Finish(true);
        return image;
    };
    const auto geometry      = Geometry::Plane(0.6f, 0.6f);
    auto       firstMaterial = std::make_shared<MeshMaterial>(MeshStandardMaterial{});
    auto       first         = scene.CreateChild<Mesh>(geometry, firstMaterial);
    first->position_.Set(-3.0f, 0.75f, 0);
    const auto one  = capture();
    const auto warm = device->ForwardPipelineBuildCount();

    // Cover textures, tint and scalar PBR edits without changing a shader or raster feature.
    for (unsigned index = 0; index < 12; ++index) {
        const auto color    = static_cast<std::uint8_t>(80 + index * 12);
        auto       material = std::make_shared<MeshMaterial>(MeshStandardMaterial{});
        material->color_    = {1, 0.2f + 0.04f * index, 0.1f, 1};
        material->map_      = std::make_shared<const Texture>(
            Image{
                     {1, 1},
                     {color, 255, 192, 255}
        },
            TextureColorSpace::SRGB);
        material->Standard()->roughness_ = 0.1f + 0.07f * index;
        material->Standard()->metalness_ = 0.03f * index;
        const auto mesh                  = scene.CreateChild<Mesh>(geometry, material);
        mesh->position_.Set(-3.0f + float(index % 6) * 1.2f, -0.65f - float(index / 6) * 0.75f, 0);
    }
    const auto many = capture();
    if (!warm || many.pixels_ == one.pixels_ || device->ForwardPipelineBuildCount() != warm) {
        throw std::runtime_error("Equivalent PBR materials changed the forward pipeline cache");
    }

    // Enabling a lobe that changes the shader is a positive control for the counter.
    firstMaterial->Standard()->clearcoat_ = 0.75f;
    static_cast<void>(capture());
    const auto extended                   = device->ForwardPipelineBuildCount();
    firstMaterial->Standard()->clearcoat_ = 0.25f;
    static_cast<void>(capture());
    if (extended <= warm || device->ForwardPipelineBuildCount() != extended) {
        throw std::runtime_error("The pipeline cache did not distinguish features from parameters");
    }
    std::cout << "12 distinct PBR materials reused the warmed forward pipeline; "
                 "clearcoat activation alone built a new variant\n";
}

/**
 * @brief Exercise eviction order and pending submissions with a small forward cache.
 * @param options Backend and context configuration for this standalone test.
 */
void VerifyForwardPipelineLru(const IsolatedOptions& options) {
    // Three pipelines compete for two resident slots on the same native device.
    constexpr PixelSize kSize{96, 64};
    auto                bounded              = options;
    bounded.forward_pipeline_cache_capacity_ = 2;
    const auto device                        = Detail::MakeDevice(bounded);

    Scene      scene;
    const auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 1.5f);
    light->position_.Set(1, 2, 4);
    OrthographicCamera camera{-2, 2, 1, -1, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView    view{scene, camera};
    Detail::Compositor compositor;

    const auto   geometry       = Geometry::Plane(0.8f, 0.8f);
    MeshMaterial standard       = MeshStandardMaterial{};
    MeshMaterial coat           = MeshStandardMaterial{};
    MeshMaterial phong          = MeshPhongMaterial{};
    standard.color_             = {0.8f, 0.2f, 0.1f, 1};
    coat.color_                 = {0.2f, 0.8f, 0.1f, 1};
    phong.color_                = {0.1f, 0.2f, 0.8f, 1};
    coat.Standard()->clearcoat_ = 0.75f;
    const auto mesh             = scene.CreateChild<Mesh>(geometry, standard);

    // Readback is used for pixel equality. Update submits without waiting on the current frame.
    const auto capture = [&](const MeshMaterial& material, bool asynchronous = false) {
        mesh->SetMaterial(material);
        const auto& frame = compositor.Build(view, kSize, 1, {0.05f, 0.05f, 0.05f, 1});
        if (asynchronous) {
            device->Update(frame);
            compositor.Finish(true);
            return Image{};
        }
        auto image = device->Readback(frame);
        compositor.Finish(true);
        return image;
    };

    const auto first  = capture(standard);
    const auto second = capture(coat);
    static_cast<void>(capture(standard));
    const auto warm = device->ForwardPipelineBuildCount();
    static_cast<void>(capture(phong, true));
    const auto third = device->ForwardPipelineBuildCount();
    if (third != warm + 1 || device->ForwardPipelineCacheSize() != 2) {
        throw std::runtime_error("The forward LRU did not enforce its two-variant capacity");
    }
    if (capture(standard).pixels_ != first.pixels_ ||
        device->ForwardPipelineBuildCount() != third) {
        throw std::runtime_error("A recent forward pipeline was evicted");
    }
    if (capture(coat).pixels_ != second.pixels_ ||
        device->ForwardPipelineBuildCount() != third + 1) {
        throw std::runtime_error("The least recent forward pipeline was not rebuilt correctly");
    }

    // Force every update to evict a different in-flight variant without inserting a readback.
    for (unsigned round = 0; round < 12; ++round) {
        static_cast<void>(capture(phong, true));
        static_cast<void>(capture(standard, true));
        static_cast<void>(capture(coat, true));
    }
    if (capture(standard).pixels_ != first.pixels_ || device->ForwardPipelineCacheSize() != 2 ||
        device->ForwardPipelineBuildCount() < third + 36) {
        throw std::runtime_error("Asynchronous forward pipeline eviction changed the result");
    }
    std::cout
        << "Forward LRU: 2 resident variants, exact pixels after rebuild and async eviction\n";
}

namespace {

/**
 * @brief Compare an odd index count at the 16-bit boundary against a large source buffer.
 * @param renderer Device used to check both native formats for exact color and coverage.
 */
void VerifyMeshIndexEncoding(Isolated& renderer) {
    constexpr PixelSize kSize{64, 48};
    constexpr std::array kTriangle{
        Vertex{{-0.75f, -0.65f, 0}, {}, {0, 0, 1}},
        Vertex{{0.75f, -0.65f, 0}, {}, {0, 0, 1}},
        Vertex{{0, 0.75f, 0}, {}, {0, 0, 1}}};
    constexpr std::array kColors{
        Color{1, 0, 0, 1}, Color{0, 1, 0, 1}, Color{0, 0, 1, 1}};
    OrthographicCamera camera{-1, 1, 1, -1, 0.1f, 20};
    camera.position_.z_ = 4;
    const auto capture = [&](std::uint32_t count) {
        // Only the final three vertices draw. Their colors follow an odd-sized index buffer.
        std::vector<Vertex> vertices(count);
        std::vector<Color> colors(count);
        std::ranges::copy(kTriangle, vertices.end() - 3);
        std::ranges::copy(kColors, colors.end() - 3);
        auto geometry = std::make_shared<const Geometry>(
            std::move(vertices),
            std::vector<std::uint32_t>{count - 3, count - 2, count - 1},
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors));
        Scene scene;
        scene.CreateChild<Mesh>(std::move(geometry), MeshBasicMaterial{});
        return renderer.RenderToImage(SceneView{scene, camera}, kSize);
    };
    constexpr std::uint32_t kBoundary = 65536;
    const auto reference = capture(3);
    if (reference.pixels_ != capture(kBoundary).pixels_ ||
        reference.pixels_ != capture(kBoundary + 1).pixels_ ||
        reference.pixels_[4 * (kSize.width_ * 24 + 32) + 2] <= 64) {
        throw std::runtime_error("Native mesh index width changed triangle coverage or color");
    }
}

}  // namespace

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
            matrix[0] = grid && index >= kGrid / 2 ? -1.0f : 1.0f;
            // Exercise both layout changes in one encoder. A different Y scale retains winding
            // but forces the first basic batch and last standard batch to use full records.
            const auto fullSlot = material.UsesSurfaceShader() ? kGrid / 2 : std::size_t{3};
            matrix[5]           = grid && index == fullSlot ? 0.875f : 1.0f;
            matrix[12]          = grid ? float(index % kSide) - 5.5f + xShift : 0.15f;
            matrix[13]          = grid ? float(index / kSide) - 5.5f : 0.15f;
            matrix[14]          = grid ? 0.0f : index == 0 ? .45f : .10f;
            const Vec3 tint     = index % 2 ? Vec3{1, .5f, .5f} : Vec3{.5f, 1, 1};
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

    // The native path must apply the same sample offsets as separate draws, including on
    // batches that have no pose data. Compare several non-centered projections in one View.
    batched.SetSsaa({.samples_ = 4});
    separate.SetSsaa({.samples_ = 4});
    const auto shiftedReference = renderer.RenderToImage(singleView, kSize);
    const auto shiftedBatched = renderer.RenderToImage(instanceView, kSize);
    if (shiftedReference.pixels_ == reference.pixels_ ||
        shiftedBatched.pixels_ != shiftedReference.pixels_) {
        throw std::runtime_error("Native instance batching changed the supersampled mesh grid");
    }
    batched.SetSsaa({});
    separate.SetSsaa({});
    if (!measure) {
        return;
    }
    VerifyMeshIndexEncoding(renderer);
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
