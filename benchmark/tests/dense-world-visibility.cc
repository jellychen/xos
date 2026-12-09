/**
 * @file dense-world-visibility.cc
 * @brief Compare sparse and dense offscreen aperture meshes using native world-space GI.
 */

#include "dense-world-visibility.h"

#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/readback-profile.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/postprocess/pass/emissive-lighting.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Build a gate with a gap between two panels carried by one indexed draw.
 * @param segments Per-axis subdivisions shared by the panels.
 * @param morph Whether to append a target that translates the panels out of the ray path.
 * @return Editable geometry whose lower panel occupies the second half of its indices.
 */
std::shared_ptr<Geometry> MakeGate(const std::array<unsigned, 3>& segments, bool morph = false) {
    const auto panel = Geometry::Box(0.12f, 0.9f, 1.3f, segments[0], segments[1], segments[2]);
    const auto source = panel->Vertices();
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    for (float location : {0.62f, -0.62f}) {
        const auto first = static_cast<std::uint32_t>(vertices.size());
        for (auto vertex : source) {
            vertex.position_.y_ += location;
            vertices.push_back(vertex);
        }
        for (auto index : panel->Indices()) {
            indices.push_back(first + index);
        }
    }
    std::vector<MorphTarget> targets;
    if (morph) {
        targets.emplace_back().positions_.assign(vertices.size(), {0, 3, 0});
    }
    return std::make_shared<Geometry>(std::move(vertices), std::move(indices),
                                      std::vector<SkinVertex>{}, std::move(targets));
}

/**
 * @brief Find the world triangle count in the same stream consumed by the GPU.
 * @param frame Completed frame that contains one lit scene view.
 * @return Number of admitted blocker triangles.
 */
std::size_t PackedTriangleCount(const Detail::Frame& frame) {
    for (const auto& operation : frame.passes_) {
        const auto* draw = std::get_if<Detail::DrawPass>(&operation);
        if (!draw || !draw->screen_lighting_ || !draw->screen_lighting_->emitters_) {
            continue;
        }
        const auto records = draw->screen_lighting_->emitters_->Packed();
        const auto first = 1 + 4 * std::size_t(records.front().x) + 2 * std::size_t(records.front().y);
        return (records.size() - first) / 3;
    }
    throw std::runtime_error("The dense aperture scene produced no world visibility records");
}

/**
 * @brief Compare same-pose images over every pixel of the receiving wall.
 * @param actual Output from the dense blocker or the first temporal frame.
 * @param expected Independent low-poly reference captured at the same pose.
 * @param label Named case included in the benchmark diagnostics.
 */
void VerifyPose(const Image& actual, const Image& expected, std::string_view label) {
    unsigned largest = 0;
    std::size_t changed = 0;
    for (std::size_t byte = 0; byte < actual.pixels_.size(); ++byte) {
        const auto error = unsigned(std::abs(int(actual.pixels_[byte]) - expected.pixels_[byte]));
        largest = std::max(largest, error);
        changed += error != 0;
    }
    std::cout << "Dense visibility " << label << ": largest " << largest << "/255, changed channels "
              << changed << '\n';
    if (largest > 2) {
        throw std::runtime_error("Dense blocker diverged from its equivalent sparse triangles");
    }
}

/**
 * @brief Render the same gate motion with either triangle representation, without a readback.
 * @param device Renderer delivering both the final image and the GPU completion fence.
 * @param compositor Owner of view state and cached dense partitions.
 * @param view Lit scene and its fixed orthographic camera.
 * @param door Gate whose model position changes outside the viewport.
 * @param small Geometry for the sparse reference.
 * @param dense Geometry for the dense version of the same gate.
 */
void BenchmarkGate(Detail::Device& device, Detail::Compositor& compositor, const SceneView& view,
                   Mesh& door, const std::shared_ptr<Geometry>& small,
                   const std::shared_ptr<Geometry>& dense) {
    constexpr PixelSize kExtent{321, 207};
    constexpr std::size_t kWarmup = 12, kFrames = 100;
    using Detail::ReadbackProfile;
    for (const auto* geometry : {&small, &dense}) {
        door.SetGeometry(*geometry);
        std::array<double, kFrames> planTimes{}, completed{};
        for (std::size_t index = 0; index < kWarmup + kFrames; ++index) {
            const auto start = ReadbackProfile::Clock::now();
            door.position_.y_ = (index / 10) % 2 ? 0.0f : 3.0f;
            const auto& frame = compositor.Build(view, kExtent, 1, {0, 0, 0, 1});
            const double plan = ReadbackProfile::Elapsed(start);
            device.RenderOffscreenAndWait(frame);
            compositor.Finish(true);
            if (index >= kWarmup) {
                planTimes[index - kWarmup] = plan;
                completed[index - kWarmup] = ReadbackProfile::Elapsed(start);
            }
        }
        std::ranges::sort(planTimes);
        std::ranges::sort(completed);
        std::cout << (geometry == &small ? "Sparse" : "Dense") << " gate plan p50 " << planTimes[49]
                  << " ms, p95 " << planTimes[94] << " ms, complete p50 " << completed[49]
                  << " ms, p95 " << completed[94] << " ms (100 frames)\n";
    }
}

}  // namespace

/**
 * @brief Check a dense gate's exact silhouette, draw range and motion using native GI.
 * @param options Active backend, shared by sparse and dense comparisons.
 * @param benchmark Also time the fixed open/close sequence without reading pixels.
 * @return Strip of the open, sparse, dense, solid and first temporal frames.
 */
Image CaptureDenseWorldVisibility(const IsolatedOptions& options, bool benchmark) {
    constexpr PixelSize kExtent{161, 103};
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(3, 2), MeshStandardMaterial{});

    MeshStandardMaterial light;
    light.emissive_ = {1, 0.15f, 0.03f, 1};
    light.emissive_intensity_ = 5.0f;
    scene.CreateChild<Mesh>(Geometry::Box(0.6f, 1.2f, 0.4f), light)->position_.Set(2.1f, 0, 0.85f);
    const auto small = MakeGate({1, 1, 1});
    const auto dense = MakeGate({4, 12, 16}, true);
    const auto door = scene.CreateChild<Mesh>(small, MeshBasicMaterial{Color{0, 0, 0, 1}});
    door->position_.Set(1.58f, 3, 0.48f);

    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 8};
    camera.position_.z_ = 4;
    const SceneView spatial{scene, camera};
    SceneView temporal{scene, camera};
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.world_diffuse_bounces_ = 3});
    temporal.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{
        .history_weight_ = 0.95f, .world_diffuse_bounces_ = 3});
    const auto device = Detail::MakeDevice(options);
    Detail::Compositor compositor{device->MaxSampledTextureExtent(),
                                  device->SupportsScreenSpaceAmbientOcclusion()};
    const auto render = [&](const SceneView& view, std::size_t* triangles = nullptr) {
        const auto& frame = compositor.Build(view, kExtent, 1, {0, 0, 0, 1});
        if (triangles) {
            *triangles = PackedTriangleCount(frame);
        }
        auto image = device->Readback(frame);
        compositor.Finish(true);
        return image;
    };

    const auto open = render(spatial);
    door->position_.y_ = 0;
    const auto sparseClosed = render(spatial);
    door->SetGeometry(Geometry::Box(0.12f, 2.14f, 1.3f));
    const auto solid = render(spatial);
    if (sparseClosed.pixels_ == open.pixels_ || sparseClosed.pixels_ == solid.pixels_) {
        throw std::runtime_error("The gate aperture did not receive partial illumination");
    }

    door->SetGeometry(dense);
    door->SetMorphWeight(0, 1);
    static_cast<void>(render(temporal));
    static_cast<void>(render(temporal));
    door->SetMorphWeight(0, 0);
    std::size_t packed = 0;
    const auto firstClosed = render(temporal, &packed);
    const auto denseClosed = render(spatial);
    if (packed < dense->Indices().size() / 3 || packed > 4096) {
        throw std::runtime_error("The complete dense mesh must fit in the bounded visibility stream");
    }
    std::cout << "Dense gate triangles " << dense->Indices().size() / 3
              << ", total visibility triangles " << packed << '\n';
    VerifyPose(denseClosed, sparseClosed, "closed aperture");
    VerifyPose(firstClosed, sparseClosed, "first frame after closing");
    door->SetMorphWeight(0, 1);
    const auto firstOpen = render(temporal);
    VerifyPose(firstOpen, open, "first frame after opening");
    door->SetMorphWeight(0, 0);

    // A draw-range edit preserves the immutable vertex identity but changes the partition key.
    dense->SetDrawRange(0, static_cast<std::uint32_t>(dense->Indices().size() / 2));
    const auto denseHalf = render(spatial);
    small->SetDrawRange(0, static_cast<std::uint32_t>(small->Indices().size() / 2));
    door->SetGeometry(small);
    const auto sparseHalf = render(spatial);
    VerifyPose(denseHalf, sparseHalf, "only the first panel selected");
    if (sparseHalf.pixels_ == sparseClosed.pixels_) {
        throw std::runtime_error("The draw-range edit did not expose a new light path");
    }

    // Publishing new connectivity under the same range must replace its cached vertex remap.
    const std::vector<std::uint32_t> original(dense->Indices().begin(), dense->Indices().end());
    auto reordered = original;
    std::ranges::rotate(reordered, reordered.begin() + reordered.size() / 2);
    dense->SetIndices(reordered);
    door->SetGeometry(dense);
    const auto denseReindexed = render(spatial);
    const auto sparsePanelSize = static_cast<std::uint32_t>(small->Indices().size() / 2);
    small->SetDrawRange(sparsePanelSize, sparsePanelSize);
    door->SetGeometry(small);
    const auto sparseSecondPanel = render(spatial);
    VerifyPose(denseReindexed, sparseSecondPanel, "published index reorder");
    if (sparseSecondPanel.pixels_ == sparseHalf.pixels_) {
        throw std::runtime_error("Opposite panels failed to expose different light paths");
    }
    dense->SetIndices(original);
    dense->SetDrawRange(0);
    small->SetDrawRange(0);

    if (benchmark) {
        BenchmarkGate(*device, compositor, spatial, *door, small, dense);
    }
    const std::array<const Image*, 6> poses{&open, &sparseClosed, &denseClosed, &solid,
                                           &firstClosed, &firstOpen};
    Image strip{{kExtent.width_ * static_cast<int>(poses.size()), kExtent.height_}, {}};
    strip.pixels_.reserve(open.pixels_.size() * poses.size());
    const int stride = kExtent.width_ * 4;
    for (int row = 0; row < kExtent.height_; ++row) {
        for (const auto* pose : poses) {
            const auto start = pose->pixels_.begin() + row * stride;
            strip.pixels_.insert(strip.pixels_.end(), start, start + stride);
        }
    }
    return strip;
}

}  // namespace XOS::Nerion::test
