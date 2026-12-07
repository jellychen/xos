/**
 * @file compositor_bench.cc
 * @brief Measures warmed CPU planning for a fixed collection of composited views.
 */

#include "../../components/nerion/compositor/compositor.h"
#include "nerion/isolated.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/scene.h"
#include "nerion/scene/mesh.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>

/**
 * @brief Check rigid geometry rejection, child traversal, and preservation of off-camera lighting.
 */
void TestCameraCulling() {
    using namespace XOS::Nerion;
    Scene              scene;
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 20};
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);
    const SceneView    view{scene, camera};
    Detail::Compositor compositor;
    const auto         geometry = Geometry::Box();
    const auto         add      = [&](Object3D& parent, Vec3 position) {
        auto mesh       = std::make_shared<Mesh>(geometry);
        mesh->position_ = position;
        parent.Add(mesh);
        return mesh;
    };
    const auto parent  = add(scene, {30, 0, 0});
    const auto child   = add(*parent, {-30, 0, 0});
    const auto edge    = add(scene, {2.1f, 0, 0});
    edge->rotation_.y_ = 0.5f;
    edge->scale_.Set(1.2f, 1, 0.5f);
    const auto override       = add(scene, {-30, 0, 0});
    override->frustum_culled_ = false;
    static_cast<void>(add(scene, {0, 0, 9}));
    static_cast<void>(add(scene, {0, 0, -30}));

    const auto& culled = compositor.Build(view, {97, 73}, 1, {});
    if (culled.draws_.size() != 3 || !std::ranges::any_of(culled.draws_, [&](const auto& draw) {
            return draw.object_ == child.get();
        })) {
        throw std::runtime_error(
            "Frustum culling discarded visible children or retained offscreen boxes");
    }
    compositor.Finish(true);
    scene.shadows_enabled_ = true;
    parent->cast_shadow_   = true;
    if (compositor.Build(view, {97, 73}, 1, {}).draws_.size() != 4) {
        throw std::runtime_error("Frustum culling discarded an offscreen shadow caster");
    }
    compositor.Finish(true);
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    if (compositor.Build(view, {97, 73}, 1, {}).draws_.size() != 6) {
        throw std::runtime_error("Frustum culling discarded possible world-space light occluders");
    }
    compositor.Finish(true);

    // Base bounds cannot establish visibility for displacement or active morph positions.
    scene.SetScreenSpaceIndirectLight(std::nullopt);
    const auto           displaced = add(scene, {28, 0, 0});
    MeshStandardMaterial material;
    material.displacement_map_ = std::make_shared<Texture>(
        Image{
            {1, 1},
            {255, 255, 255, 255}
    },
        TextureColorSpace::LINEAR);
    material.displacement_scale_ = 28;
    displaced->material_         = material;
    MorphTarget target;
    target.positions_.resize(geometry->Vertices().size(), {-28, 0, 0});
    auto morphed = std::make_shared<Mesh>(std::make_shared<Geometry>(
        std::vector<Vertex>{geometry->Vertices().begin(), geometry->Vertices().end()},
        std::vector<std::uint32_t>{geometry->Indices().begin(), geometry->Indices().end()},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{std::move(target)}));
    morphed->position_.Set(28, 0, 0);
    morphed->SetMorphWeight(0, 1);
    scene.Add(morphed);
    if (compositor.Build(view, {97, 73}, 1, {}).draws_.size() != 6) {
        throw std::runtime_error(
            "Camera culling rejected a mesh whose vertices can leave its base box");
    }
    compositor.Finish(true);
}

/**
 * @brief Verifies that Bloom reuses both offscreen buffers when a stack repeats the effect.
 */
void TestBloomTargets() {
    using namespace XOS::Nerion;
    const ViewGroup       root;
    Detail::Compositor    compositor;
    const std::array      effects{PostEffect::Bloom(1, 4, 2), PostEffect::Bloom(0.5f, 3, 2)};
    const auto&           frame = compositor.Build(root, {97, 73}, 1, {}, {}, true, effects);
    std::vector<unsigned> destinations;
    std::vector<unsigned> resolves;
    for (const auto& operation : frame.passes_) {
        const auto* pass = std::get_if<Detail::PostProcessPass>(&operation);
        if (pass && pass->effect_.kind_ == PostEffect::BLOOM_CONVOLUTION) {
            destinations.push_back(pass->target_);
        } else if (pass && pass->overlay_) {
            resolves.push_back(*pass->overlay_);
        }
    }
    if (destinations.size() != 4 || resolves.size() != 2 || destinations[0] != destinations[2] ||
        destinations[1] != destinations[3] || destinations[0] == destinations[1] ||
        resolves[0] != destinations[1] || resolves[1] != destinations[1] ||
        frame.targets_[destinations[0]].size_ != PixelSize{49, 37}) {
        throw std::runtime_error("Bloom did not reuse a correctly sized convolution pair");
    }

    // Six identical View stacks consume their outputs immediately and can all borrow the same
    // full-size output slot and two half-size convolution slots.
    const Canvas2D canvas;
    ViewGroup      tiles;
    for (int i = 0; i < 6; ++i) {
        auto& tile = tiles.Add(CanvasView{canvas});
        tile.SetBounds({float(i * 97), 0, 97, 73});
        tile.SetPostEffects({PostEffect::Bloom(1, 4, 2)});
    }
    const auto& tiled = compositor.Build(tiles, {6 * 97, 73}, 1, {});
    if (tiled.post_process_scratch_.size() != 3) {
        throw std::runtime_error("Sibling View effects did not share all three scratch targets");
    }
}

/**
 * @brief Measures the warmed CPU compositor using repeated views, clipping and grouped opacity.
 * @return Zero when the run completes successfully, or a nonzero exit status on failure.
 */
int main() {
    TestBloomTargets();
    TestCameraCulling();
    /**
     * @brief Number of views in the synthetic dashboard.
     */
    constexpr int viewCount = 96;

    /**
     * @brief Rectangles per view.
     */
    constexpr int rectangleCount = 64;

    /**
     * @brief Allows intermediate slots and CPU buffers to stabilize.
     */
    constexpr int warmupFrames = 100;

    /**
     * @brief Fixed benchmark framebuffer.
     */
    constexpr auto frameSize = XOS::Nerion::PixelSize{1920, 1080};

    /**
     * @brief Shared drawing commands for all 96 views.
     */
    XOS::Nerion::Canvas2D canvas;
    for (int i = 0; i < rectangleCount; ++i) {
        canvas.FillRect({float(i % 8) * 14, float(i / 8) * 11, 12, 9}, {0.2f, 0.5f, 1, 1});
    }

    /**
     * @brief Root retaining the visible grid.
     */
    XOS::Nerion::ViewGroup root;
    for (int i = 0; i < viewCount; ++i) {
        /**
         * @brief Current tile in the grid.
         */
        auto& view = root.Add(XOS::Nerion::CanvasView{canvas});
        view.SetBounds({float(i % 12) * 155, float(i / 12) * 130, 120, 90});
        if (i % 4 == 0) {
            view.SetFilters({XOS::Nerion::ViewFilter::Opacity(0.75f)});
        }
    }

    /**
     * @brief Reuses its frame and intermediate slot buffers.
     */
    XOS::Nerion::Detail::Compositor compositor;
    for (int frame = 0; frame < warmupFrames; ++frame) {
        static_cast<void>(compositor.Build(root, frameSize, 1, {}));
    }

    /**
     * @brief Per-frame CPU planning times in milliseconds.
     */
    std::array<double, 1000> samples{};

    /**
     * @brief Frame operation count for the measured workload.
     */
    std::size_t operationCount{};

    /**
     * @brief Peak simultaneous image slots plus the destination.
     */
    std::size_t targetCount{};
    for (auto& elapsed : samples) {
        /**
         * @brief Start of one plan build.
         */
        const auto start = std::chrono::steady_clock::now();

        /**
         * @brief Current compiled frame.
         */
        const auto& plan = compositor.Build(root, frameSize, 1, {});
        elapsed =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        operationCount = plan.passes_.size();
        targetCount    = plan.targets_.size();
        if (plan.canvas_.size() != viewCount * rectangleCount) {
            throw std::runtime_error("Compositor benchmark lost rectangle instances");
        }
    }
    std::ranges::sort(samples);
    std::cout << viewCount << " views, " << viewCount * rectangleCount << " rectangles, "
              << operationCount << " operations, " << targetCount << " target slots\n"
              << "CPU frame planning p50: " << samples[499] << " ms, p95: " << samples[949]
              << " ms\n";
}
