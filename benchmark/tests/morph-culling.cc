/**
 * @file morph-culling.cc
 * @brief Regress animated triangle bounds and measure sparse native instance submissions.
 */

#include "morph-culling.h"

#include "nerion/compositor/compositor.h"
#include "nerion/isolated.h"
#include "nerion/renderable/instanced-mesh.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/group.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/material/normal.h"
#include "nerion/scene/scene.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/morph-deltas.h"
#include "../../components/nerion/scene/instance-culling.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

// Match the framebuffer and number of visible placements in BenchmarkDenseMorphs in Three.js.
constexpr PixelSize   kDenseSize{384, 256};
constexpr std::size_t kDenseCount = 12000;

/**
 * @brief Configure linear output shared by the native and browser fixtures.
 * @param renderer Backend recording the native fixture.
 */
void ConfigureCapture(Isolated& renderer) {
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0.0625f, 0.125f, 0.25f, 1});
}

/**
 * @brief Generate the same indexed 16 by 16 panel used by Three.js PlaneGeometry.
 * @return Tessellated panel with one relative translation target.
 */
std::shared_ptr<const Geometry> BuildBenchmarkPanel() {
    constexpr unsigned kSegments = 16;
    constexpr unsigned kRow      = kSegments + 1;
    std::vector<Vertex>        vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(kRow * kRow);
    indices.reserve(kSegments * kSegments * 6);
    for (unsigned y = 0; y < kRow; ++y) {
        for (unsigned x = 0; x < kRow; ++x) {
            // Match Three.js top-left vertex order and counterclockwise triangles.
            const float u = float(x) / kSegments;
            const float v = float(y) / kSegments;
            vertices.push_back({{0.75f * (u - 0.5f), 0.75f * (0.5f - v), 0}, {u, v}, {0, 0, 1}});
            if (x < kSegments && y < kSegments) {
                const auto a = y * kRow + x;
                indices.insert(indices.end(), {a, a + kRow, a + 1, a + kRow, a + kRow + 1, a + 1});
            }
        }
    }
    MorphTarget shift;
    shift.positions_.assign(vertices.size(), Vec3{0.25f, 0, 0});
    return std::make_shared<const Geometry>(std::move(vertices), std::move(indices),
        std::vector<SkinVertex>{}, std::vector{std::move(shift)});
}

/**
 * @brief Place a separately visible, tessellated Morph panel at each grid location.
 * @return Instanced normal material mesh shared by the profiling and readback benchmarks.
 */
std::shared_ptr<InstancedMesh> BuildDenseMorphGrid() {
    constexpr std::size_t kColumns = 120;
    const auto mesh = std::make_shared<InstancedMesh>(
        BuildBenchmarkPanel(), MeshNormalMaterial{}, kDenseCount);
    mesh->SetMorphWeight(0, 1);
    for (std::size_t slot = 0; slot < kDenseCount; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        // The target adds half of a pixel to X, centering a distinct one-pixel footprint.
        matrix[0] = matrix[5] = 0.0625f;
        matrix[12] = float(10 + 3 * (slot % kColumns)) / 32.0f - 6.0f;
        matrix[13] = (28.5f + 2.0f * float(slot / kColumns)) / 32.0f - 4.0f;
        mesh->SetMatrixAt(slot, matrix);
    }
    return mesh;
}

/**
 * @brief Exercise hierarchy reuse, explicit poses and edits on a non-power-of-two source.
 * @param renderer Device used to verify both optimized and exhaustive submissions.
 */
void VerifyInstanceRanges(Isolated& renderer) {
    constexpr PixelSize kSize{128, 128};
    constexpr std::size_t kCapacity = 517;
    constexpr std::size_t kFirst    = 127;
    constexpr std::size_t kDisplace = 163;
    constexpr std::size_t kRestore  = 400;
    constexpr std::size_t kEdited   = 300;
    const auto panel    = Geometry::Plane(0.45f, 0.45f);
    const auto vertices = panel->Vertices();
    const auto indices  = panel->Indices();
    MorphTarget shift;
    shift.positions_.assign(vertices.size(), Vec3{12, 0, 0});
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>{vertices.begin(), vertices.end()},
        std::vector<std::uint32_t>{indices.begin(), indices.end()}, std::vector<SkinVertex>{},
        std::vector{std::move(shift)});

    std::vector<MeshInstance> slots(kCapacity);
    for (std::size_t slot = 0; slot < slots.size(); ++slot) {
        // One leaf lies inside the frustum while several large contiguous ranges lie outside.
        auto& transform = slots[slot].matrix_;
        transform[0]    = slot % 2 ? -0.75f : 0.75f;
        transform[4]    = float(slot % 5) / 10;
        transform[12]   = slot >= 128 && slot < 256 ? 0.5f : 12;
        transform[13]   = 0.5f;
    }
    slots[kFirst].matrix_[12] = -1;
    slots[kFirst].color_      = {0.5f, 1, 0.25f};
    slots[kRestore].matrix_[13] = -0.85f;
    slots[kRestore].color_      = {1, 0.5f, 0.25f};
    const auto data = std::make_shared<InstanceData>(std::move(slots));
    const auto mesh = std::make_shared<InstancedMesh>(geometry, MeshBasicMaterial{}, data);
    mesh->SetMorphWeight(0, 0.03125f);
    mesh->SetMorphAt(kDisplace, std::array{1.0f});
    // Undo the positive translations after the local 0.75 scale has been applied to the delta.
    constexpr std::array kBringInside{-4.0f / 3.0f};
    mesh->SetMorphAt(kRestore, kBringInside);
    mesh->SetMorphAt(kCapacity - 1, kBringInside);
    mesh->SetCount(kCapacity - 2);

    Scene scene;
    const auto parent = std::make_shared<Group>();
    parent->rotation_.z_ = 0.17f;
    parent->scale_.Set(0.85f, 0.95f, 1);
    parent->Add(mesh);
    scene.Add(parent);
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    Detail::Compositor planner;
    ConfigureCapture(renderer);
    const auto check = [&](std::size_t expected) {
        mesh->frustum_culled_ = false;
        const auto full = renderer.RenderToImage(view, kSize);
        mesh->frustum_culled_ = true;
        const auto sparse = renderer.RenderToImage(view, kSize);
        const auto drawn = planner.Build(view, kSize, 1, {}).draws_.size();
        planner.Finish(false);
        if (drawn != expected) {
            throw std::runtime_error("Instance range culling expected " + std::to_string(expected) +
                                     " placements, got " + std::to_string(drawn));
        }
        if (sparse.pixels_ != full.pixels_) {
            throw std::runtime_error("Instance range culling changed the rendered pixels");
        }
    };
    // One inherited placement and one explicit pose survive in addition to the inner leaf.
    check(129);
    mesh->SetCount(kCapacity);
    check(130);

    // Detach the shared source, then move a second slot in the previously excluded warm leaf.
    auto moved = mesh->GetMatrixAt(kEdited);
    moved[12]  = -0.35f;
    mesh->SetMatrixAt(kEdited, moved);
    check(131);
    mesh->SetMatrixAt(kEdited + 1, moved);
    check(132);
    mesh->SetMatrixAt(kEdited, data->Instances()[kEdited].matrix_);
    mesh->SetMatrixAt(kEdited + 1, data->Instances()[kEdited + 1].matrix_);
    check(130);
    if (data->Instances()[kEdited].matrix_[12] != 12 ||
        data->Instances()[kEdited + 1].matrix_[12] != 12) {
        throw std::runtime_error("Editing instance range bounds mutated the shared source");
    }

    // Clear the explicit pose and let the visibility merge return to inherited weights.
    mesh->ClearMorphAt(kRestore);
    check(129);
}

/**
 * @brief Compare a reused vertex stream with independent GPU evaluation of the same pose.
 * @param renderer Backend used to check material groups, colors, normals and per-slot edits.
 */
void VerifySharedMorphBake(Isolated& renderer) {
    constexpr PixelSize   kSize{192, 192};
    constexpr std::size_t kSide = 12;
    constexpr std::size_t kCount = kSide * kSide;
    constexpr std::size_t kOverride = kCount - 1;
    const auto panel = BuildBenchmarkPanel();
    const auto vertices = panel->Vertices();
    const auto indices = panel->Indices();
    auto target = panel->MorphTargets().front();
    target.normals_.assign(vertices.size(), Vec3{0, 0.25f, 0});
    target.tangents_.assign(vertices.size(), Vec3{0.25f, 0, 0});
    target.colors_.assign(vertices.size(), Color{0.25f, 0, -0.25f, 0.25f});
    const auto source = std::make_shared<const Geometry>(
        std::vector<Vertex>{vertices.begin(), vertices.end()},
        std::vector<std::uint32_t>{indices.begin(), indices.end()}, std::vector<SkinVertex>{},
        std::vector{target}, std::vector<Geometry::SecondaryUv>{},
        std::vector<Color>(vertices.size(), Color{0.25f, 0.5f, 0.75f, 0.5f}));
    // Both material groups borrow one result. The draw interval excludes one end triangle each.
    const auto half = source->DrawElementCount() / 2;
    source->AddGroup(0, half, 0);
    source->AddGroup(half, half, 1);
    source->SetDrawRange(3, 2 * half - 6);
    MeshBasicMaterial basic;
    basic.unlit_.alpha_mode_   = MeshBasicOptions::AlphaMode::MASK;
    basic.unlit_.alpha_cutoff_ = 0.5f;
    const auto mesh = std::make_shared<InstancedMesh>(source, basic, kCount);
    mesh->materials_ = {basic, MeshNormalMaterial{}};
    mesh->SetMorphWeight(0, 0.5f);
    mesh->SetMorphAt(kOverride, std::array{-0.5f});
    for (std::size_t slot = 0; slot < kCount; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        matrix[12] = float(slot % kSide) - 5.5f;
        matrix[13] = float(slot / kSide) - 5.5f;
        mesh->SetMatrixAt(slot, matrix);
    }
    Scene scene;
    scene.Add(mesh);
    OrthographicCamera camera{-6, 6, 6, -6, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    Detail::Compositor planner;
    const auto& first = planner.Build(view, kSize, 1, {});
    if (first.draws_.size() != 2 * kCount) {
        throw std::runtime_error("Shared Morph fixture did not record both material groups");
    }
    // A different pose still uses the same material, while the other group owns its settings.
    if (&first.draws_.front().Material() != &first.draws_[kOverride].Material() ||
        &first.draws_.front().Material() == &first.draws_[kCount].Material()) {
        throw std::runtime_error("Instance packets lost their shared material identity");
    }
    const auto cached = first.draws_.front().geometry_;
    if (cached == source ||
        first.draws_[kOverride].geometry_ != source || first.draws_[kCount].geometry_ != cached ||
        !first.draws_.front().Morph().empty() || first.draws_[kOverride].Morph().empty() ||
        first.draws_.front().range_.first_ != 3 ||
        first.draws_.front().range_.count_ != half - 3 ||
        cached->Vertices().front().tangent_.x_ != 0.125f) {
        throw std::runtime_error("Shared Morph geometry changed draw ranges or independent poses");
    }
    planner.Finish(false);
    const auto& again = planner.Build(view, kSize, 1, {});
    if (again.draws_.front().geometry_ != cached) {
        throw std::runtime_error("An unchanged pose failed to keep its vertex buffer identity");
    }
    planner.Finish(false);

    ConfigureCapture(renderer);
    // Exercise the same baked vertex stream in both the camera and light's depth atlas.
    const auto receiver = std::make_shared<Mesh>(Geometry::Plane(12, 12), MeshStandardMaterial{});
    receiver->position_.z_ = -0.6f;
    receiver->receive_shadow_ = true;
    scene.Add(receiver);
    const auto light = std::make_shared<DirectionalLight>(Color{1, 1, 1, 1}, 2);
    light->position_.Set(3, 4, 6);
    light->cast_shadow_ = true;
    scene.Add(light);
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 128;
    mesh->cast_shadow_ = true;
    const auto baked = renderer.RenderToImage(view, kSize);
    mesh->cast_shadow_ = false;
    if (renderer.RenderToImage(view, kSize).pixels_ == baked.pixels_) {
        throw std::runtime_error("The shared Morph fixture failed to exercise shadow coverage");
    }
    mesh->cast_shadow_ = true;
    // Equivalent, independently owned weights exercise the native shader for every placement.
    for (std::size_t slot = 0; slot < kOverride; ++slot) {
        mesh->SetMorphAt(slot, std::array{0.5f});
    }
    const auto gpu = renderer.RenderToImage(view, kSize);
    if (gpu.pixels_ != baked.pixels_) {
        throw std::runtime_error("Reusing the pose changed shaded, masked or shadow pixels");
    }
    for (std::size_t slot = 0; slot < kOverride; ++slot) {
        mesh->ClearMorphAt(slot);
    }
    mesh->materials_[0].alpha_hash_ = true;
    const auto& hashed = planner.Build(view, kSize, 1, {});
    if (hashed.draws_.front().geometry_ != source || hashed.draws_.front().Morph().empty()) {
        throw std::runtime_error("Alpha hash lost its original bind-pose positions");
    }
    planner.Finish(false);

    // This product rounds to one before adding -1 without contraction, but not with FMA.
    constexpr float kStep = std::numeric_limits<float>::epsilon();
    std::vector<Vertex> sensitive(vertices.begin(), vertices.end());
    sensitive.front().position_.x_ = -1;
    target.positions_.front().x_ = 1 - kStep;
    const Geometry uncertain{std::move(sensitive),
        std::vector<std::uint32_t>{indices.begin(), indices.end()}, std::vector<SkinVertex>{},
        std::vector{std::move(target)}};
    if (Detail::BakeMeshMorph(uncertain, Detail::ActiveMorphs(uncertain, std::array{1 + kStep}))) {
        throw std::runtime_error("A pose sensitive to shader contraction was baked on the CPU");
    }
}

/**
 * @brief Exercise retained instance records when only a pose, placement, count or camera changes.
 * @param renderer Device used to compare updated and restored raster output.
 */
void VerifyRetainedInstanceRecords(Isolated& renderer) {
    constexpr PixelSize   kSize{128, 96};
    constexpr std::size_t kCount = 48;
    const auto mesh = std::make_shared<InstancedMesh>(
        BuildBenchmarkPanel(), MeshBasicMaterial{{1, 0.75f, 0.5f, 1}}, kCount);
    for (std::size_t slot = 0; slot < kCount; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        matrix[12] = float(slot % 8) - 3.5f;
        matrix[13] = float(slot / 8) - 2.5f;
        mesh->SetMatrixAt(slot, matrix);
    }
    Scene scene;
    scene.Add(mesh);
    OrthographicCamera camera{-4, 4, 3, -3, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    ConfigureCapture(renderer);
    mesh->SetMorphWeight(0, 0.5f);
    const auto draw = [&] { return renderer.RenderToImage(view, kSize); };
    const auto image = draw();
    const auto steady = draw();
    const auto unchanged = renderer.LastMeshInstanceStats();
    if (steady.pixels_ != image.pixels_ || unchanged.uploaded_bytes_ || !unchanged.reused_bytes_) {
        throw std::runtime_error("An unchanged mesh rewrote its native instance stream");
    }

    // The packed offset and count are unchanged even though the separate influence data differs.
    mesh->SetMorphWeight(0, -0.5f);
    const auto morphed = draw();
    const auto poseOnly = renderer.LastMeshInstanceStats();
    if (morphed.pixels_ == image.pixels_ || poseOnly.uploaded_bytes_ ||
        poseOnly.reused_bytes_ != unchanged.reused_bytes_) {
        throw std::runtime_error("A coefficient edit reuploaded instances or left stale Morph pixels");
    }
    mesh->SetMorphWeight(0, 0.5f);

    // Edit the first slot's own matrix and RGB, then shorten and restore the active interval.
    const auto original = mesh->GetMatrixAt(0);
    auto moved = original;
    moved[12] += 0.25f;
    mesh->SetMatrixAt(0, moved);
    mesh->SetColorAt(0, {0.25f, 1, 1});
    if (draw().pixels_ == image.pixels_ || !renderer.LastMeshInstanceStats().uploaded_bytes_) {
        throw std::runtime_error("An edited placement read stale GPU instance data");
    }
    mesh->SetMatrixAt(0, original);
    mesh->SetColorAt(0, {1, 1, 1});
    mesh->SetCount(kCount - 8);
    if (draw().pixels_ == image.pixels_) {
        throw std::runtime_error("A shorter instance prefix still rendered its old tail");
    }
    mesh->SetCount(kCount);
    camera.position_.x_ = 0.25f;
    camera.LookAt(0.25f, 0, 0);
    if (draw().pixels_ == image.pixels_ || !renderer.LastMeshInstanceStats().uploaded_bytes_) {
        throw std::runtime_error("A moved camera reused instance records with outdated transforms");
    }
    camera.position_.x_ = 0;
    camera.LookAt(0, 0, 0);
    if (draw().pixels_ != image.pixels_) {
        throw std::runtime_error("Restoring the camera and instance prefix changed the frame");
    }
}

}  // namespace

/**
 * @brief Confirm that inherited and per-instance weights cull only invisible triangles.
 * @param renderer Device used for the exact coverage comparison.
 */
void VerifyMorphCulling(Isolated& renderer) {
    constexpr PixelSize kSize{128, 128};
    const auto panel    = Geometry::Plane(0.75f, 0.75f);
    const auto vertices = panel->Vertices();
    const auto indices  = panel->Indices();
    MorphTarget relative;
    MorphTarget absolute;
    MorphTarget color;
    relative.positions_.assign(vertices.size(), Vec3{5, 0, 0});
    absolute.relative_ = false;
    // Absolute geometry canonicalizes to a +3 displacement before calculating bounds.
    for (const auto& vertex : vertices) {
        absolute.positions_.push_back({vertex.position_.x_ + 3, vertex.position_.y_, 0});
    }
    color.colors_.assign(vertices.size(), Color{0, -0.25f, 0, 0});
    const auto geometry = std::make_shared<const Geometry>(
        std::vector<Vertex>{vertices.begin(), vertices.end()},
        std::vector<std::uint32_t>{indices.begin(), indices.end()},
        std::vector<SkinVertex>{}, std::vector{relative, absolute, color});
    geometry->AddGroup(0, 3, 0);
    geometry->AddGroup(3, 3, 1);
    constexpr Color kWarm{1, 0.5f, 0.25f, 1};
    constexpr Color kCool{0.25f, 0.5f, 1, 1};
    const auto instances = std::make_shared<InstancedMesh>(geometry, MeshBasicMaterial{kWarm}, 6);
    instances->materials_ = {MeshBasicMaterial{kWarm}, MeshBasicMaterial{kCool}};
    instances->SetMorphWeight(0, 1);
    instances->SetMorphWeight(2, 1);
    instances->SetMorphAt(1, std::array{-1.0f, 0.0f, 0.0f});
    instances->SetMorphAt(2, std::array{1.0f, -1.0f, 0.0f});
    instances->SetMorphAt(4, std::array{0.0f, 0.0f, 1.0f});
    instances->SetMorphAt(5, std::array{0.0f, 0.0f, 0.0f});
    // The first three placements morph into view. The others leave it or stay outside it.
    constexpr std::array kPlacementX{-5.75f, 5.75f, -2.0f, 0.0f, 6.0f, 6.0f};
    for (std::size_t slot = 0; slot < kPlacementX.size(); ++slot) {
        auto matrix = instances->GetMatrixAt(slot);
        matrix[4]  = 0.25f;
        matrix[12] = kPlacementX[slot];
        matrix[13] = slot == 2 ? -1.0f : 0.25f;
        instances->SetMatrixAt(slot, matrix);
    }

    Scene scene;
    scene.Add(instances);
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    Detail::Compositor planner;
    const auto count = [&] {
        const auto placed = planner.Build(view, kSize, 1, {}).draws_.size();
        planner.Finish(false);
        return placed;
    };
    ConfigureCapture(renderer);
    instances->frustum_culled_ = false;
    const auto full = renderer.RenderToImage(view, kSize);
    if (count() != 12) {
        throw std::runtime_error("Disabling culling must keep two groups for each placement");
    }
    instances->frustum_culled_ = true;
    const auto sparse = renderer.RenderToImage(view, kSize);
    // The two color groups ensure an empty or truncated image cannot pass trivially.
    const auto warm = std::ranges::count(sparse.pixels_, std::uint8_t{255});
    if (count() != 6 || full.pixels_ != sparse.pixels_ || warm < 128 * 128 + 500) {
        throw std::runtime_error("Morph camera culling changed coverage or kept invisible groups");
    }
    scene.shadows_enabled_ = true;
    const auto key = std::make_shared<DirectionalLight>();
    key->cast_shadow_ = true;
    key->position_.Set(2, 3, 4);
    scene.Add(key);
    instances->cast_shadow_ = true;
    if (count() != 12) {
        throw std::runtime_error("Camera culling dropped potential offscreen shadow casters");
    }

    // An invalid delta can remain dormant. Its active pose must never produce a cullable box.
    relative.positions_.front().x_ = std::numeric_limits<float>::infinity();
    const Geometry uncertain{std::vector<Vertex>{vertices.begin(), vertices.end()},
        std::vector<std::uint32_t>{indices.begin(), indices.end()},
        std::vector<SkinVertex>{}, std::vector{std::move(relative)}};
    if (!uncertain.TriangleBoundsForMorph(std::array{0.0f}) ||
        uncertain.TriangleBoundsForMorph(std::array{1.0f})) {
        throw std::runtime_error("Active unbounded morph deltas must keep camera coverage");
    }
    VerifyInstanceRanges(renderer);
    VerifySharedMorphBake(renderer);
    VerifyRetainedInstanceRecords(renderer);
}

/**
 * @brief Time the same 12,000 animated placements with camera culling on and off.
 * @param renderer Backend used to render the offscreen target and read it for verification.
 * @return Validated sparse frame in linear color.
 */
Image BenchmarkMorphCulling(Isolated& renderer) {
    VerifyMorphCulling(renderer);
    constexpr PixelSize kSize{384, 256};
    constexpr std::size_t kCount   = 12000;
    constexpr std::size_t kFirst   = 6500;
    constexpr std::size_t kVisible = 24;
    constexpr std::size_t kSamples = 16;
    constexpr std::size_t kBatch   = 4;
    const auto geometry = BuildBenchmarkPanel();
    const auto mesh = std::make_shared<InstancedMesh>(
        geometry, MeshBasicMaterial{{0.25f, 0.75f, 1, 1}}, kCount);
    mesh->SetMorphWeight(0, 1);
    for (std::size_t slot = 0; slot < kCount; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        // A contiguous run in the interior is visible. The rest remains in the same source mesh.
        const bool visible = slot >= kFirst && slot < kFirst + kVisible;
        const auto cell    = visible ? slot - kFirst : slot;
        matrix[12] = 1.5f * float(cell % 6) - 4.0f + (visible ? 0 : 16.0f);
        matrix[13] = 1.5f * float(cell / 6 % 4) - 2.25f;
        mesh->SetMatrixAt(slot, matrix);
    }
    Scene scene;
    scene.Add(mesh);
    OrthographicCamera camera{-6, 6, 4, -4, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    std::array<Detail::Compositor, 2> planners;
    ConfigureCapture(renderer);
    mesh->frustum_culled_ = false;
    const auto full = renderer.RenderToImage(view, kSize);
    const auto fullStats = renderer.LastMeshInstanceStats();
    mesh->frustum_culled_ = true;
    const auto sparse = renderer.RenderToImage(view, kSize);
    const auto sparseStats = renderer.LastMeshInstanceStats();
    if (full.pixels_ != sparse.pixels_ || fullStats.placements_ != kCount ||
        sparseStats.placements_ != kVisible) {
        throw std::runtime_error("Sparse morph benchmark produced different pixels or placements");
    }

    // Count how many matrices reach the per-slot tests, using the compositor's exact clip volume.
    const auto& frame = planners[1].Build(view, kSize, 1, {});
    const Detail::CameraFrustum frustum{frame.lighting_.front().world_to_clip_, kSize};
    const auto bounds = geometry->TriangleBoundsForMorph(mesh->GetMorphWeights()->ResolvedValues());
    if (!bounds) {
        throw std::runtime_error("The benchmark requires a finite inherited Morph bound");
    }
    std::size_t candidates = 0;
    Detail::InstanceCulling::Visit(*mesh, &*bounds, Detail::Matrix{1}, &frustum,
        [&](std::size_t, const MeshInstance&, std::span<const float>, bool) { ++candidates; });
    planners[1].Finish(false);
    if (candidates > Detail::InstanceBoundsIndex::leaf_capacity_) {
        throw std::runtime_error("The sparse benchmark reached more than one instance leaf");
    }

    // Time CPU planning independently from the complete frame. Readback is used only by the test.
    using Clock = std::chrono::steady_clock;
    std::array<std::array<double, kSamples>, 2> planTimes{}, frameTimes{};
    for (std::size_t batch = 0; batch < kSamples / kBatch; ++batch) {
        // Retain a planner per mode so destroying a prior full plan is not timed as culling.
        for (std::size_t order = 0; order < planTimes.size(); ++order) {
            const auto mode = (batch + order) % planTimes.size();
            mesh->frustum_culled_ = mode != 0;
            auto& planner = planners[mode];
            static_cast<void>(planner.Build(view, kSize, 1, {}));
            planner.Finish(false);
            static_cast<void>(renderer.RenderToImage(view, kSize));
            for (std::size_t i = 0; i < kBatch; ++i) {
                const auto sample = batch * kBatch + i;
                auto start = Clock::now();
                const auto placements = planner.Build(view, kSize, 1, {}).draws_.size();
                planner.Finish(false);
                planTimes[mode][sample] =
                    std::chrono::duration<double, std::milli>(Clock::now() - start).count();
                if (placements != (mode ? kVisible : kCount)) {
                    throw std::runtime_error("The benchmark draw plan changed during measurement");
                }
                start = Clock::now();
                static_cast<void>(renderer.RenderToImage(view, kSize));
                frameTimes[mode][sample] =
                    std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            }
        }
    }
    for (std::size_t mode = 0; mode < planTimes.size(); ++mode) {
        std::ranges::sort(planTimes[mode]);
        std::ranges::sort(frameTimes[mode]);
    }
    constexpr std::size_t kMedian = kSamples / 2;
    std::cout << "Morph culling 12000 -> 24 placements, exact RGBA, 384x256, " << kSamples
              << " samples/mode\n  placements reaching fine culling " << candidates
              << "\n  planning p50 " << planTimes[0][kMedian] << " -> "
              << planTimes[1][kMedian] << " ms\n  render + readback p50 "
              << frameTimes[0][kMedian] << " -> " << frameTimes[1][kMedian] << " ms\n";
    return sparse;
}

/**
 * @brief Verify that a shared opaque run cannot change neighboring transforms or blend order.
 */
void VerifyMixedInstanceProjection() {
    constexpr std::size_t kCount = 256;
    const auto geometry = Geometry::Plane(0.4f, 0.4f);
    const auto first    = std::make_shared<Mesh>(geometry, MeshBasicMaterial{});
    const auto batch    = std::make_shared<InstancedMesh>(geometry, MeshBasicMaterial{}, kCount);
    const auto last     = std::make_shared<Mesh>(geometry, MeshBasicMaterial{});
    const auto parent   = std::make_shared<Group>();
    auto far            = batch->GetMatrixAt(kCount - 1);
    far[14]             = -1.0f;
    batch->SetMatrixAt(kCount - 1, far);
    parent->Add(batch);
    first->position_.x_ = -0.6f;
    last->position_.x_  = 0.6f;

    Scene scene;
    scene.Add(first);
    scene.Add(parent);
    scene.Add(last);
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    Detail::Compositor planner;

    const auto& opaque = planner.Build(view, {96, 96}, 1, {});
    // The two independent meshes bound the opaque run, so both projection gaps must be filled.
    if (opaque.draws_.size() != kCount + 2 || opaque.draws_.front().object_ != first.get() ||
        opaque.draws_.back().object_ != last.get()) {
        throw std::runtime_error("A shared placement run changed opaque traversal order");
    }
    for (const auto& draw : opaque.draws_) {
        if (draw.transform_ != opaque.lighting_.front().world_to_clip_ * draw.model_) {
            throw std::runtime_error("A shared placement run changed its camera projection");
        }
    }
    planner.Finish(true);

    // Only the ancestor changes. Its effective opacity must still sort every placement by depth.
    parent->SetOpacity(0.5f);
    const auto& blended = planner.Build(view, {96, 96}, 1, {});
    if (blended.draws_.size() != kCount + 2 ||
        blended.draws_[1].object_ != last.get() ||
        blended.draws_[2].object_ != batch.get() ||
        !blended.draws_[2].Material().Transparent() ||
        blended.draws_[2].model_[3].z != -1 ||
        blended.draws_.back().model_[3].z != 0) {
        throw std::runtime_error("Inherited opacity did not sort the shared placements");
    }
    planner.Finish(true);
}

/**
 * @brief Measure the same dense grid of lit triangle meshes as the WebGL reference.
 * @param renderer Backend used for synchronized offscreen sampling and pixel validation.
 * @return Stable pixels showing each panel's view-space normal.
 */
Image BenchmarkDenseMorphs(Isolated& renderer) {
    VerifyMixedInstanceProjection();
    constexpr auto kSize  = kDenseSize;
    constexpr auto kCount = kDenseCount;
    constexpr std::size_t kWarm    = 4;
    constexpr std::size_t kSamples = 16;
    const auto mesh = BuildDenseMorphGrid();
    Scene scene;
    scene.Add(mesh);
    OrthographicCamera camera{-6, 6, 4, -4, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    ConfigureCapture(renderer);
    static_cast<void>(renderer.RenderToImage(view, kSize));
    const auto cold = renderer.LastMeshInstanceStats();
    for (std::size_t warm = 1; warm < kWarm; ++warm) {
        static_cast<void>(renderer.RenderToImage(view, kSize));
    }
    const auto reference = renderer.RenderToImage(view, kSize);
    const auto stats     = renderer.LastMeshInstanceStats();
    std::size_t panels   = 0;
    for (std::size_t channel = 2; channel < reference.pixels_.size(); channel += 4) {
        panels += reference.pixels_[channel] == 255;
    }
    if (panels != kCount || stats.placements_ != kCount) {
        throw std::runtime_error("Dense Morph grid did not cover all placement centers");
    }
    if (stats.draw_calls_ != 1) {
        throw std::runtime_error("A dense compatible mesh group must fit one native draw");
    }
    if (!cold.uploaded_bytes_ || stats.uploaded_bytes_ ||
        stats.reused_bytes_ != cold.uploaded_bytes_ + cold.reused_bytes_) {
        throw std::runtime_error("Steady dense instances did not reuse their GPU records");
    }

    using Clock = std::chrono::steady_clock;
    std::array<double, kSamples> elapsed{};
    std::array<double, kSamples> refreshed{};
    // Normal debug output ignores instance RGB, so changing it forces an equally sized upload
    // without altering the camera, animation, vertex workload or rendered pixels.
    for (std::size_t sample = 0; sample < refreshed.size(); ++sample) {
        for (unsigned order = 0; order < 2; ++order) {
            // Alternate ordering to avoid charging CPU or GPU warm-up to just one mode.
            const bool refresh = (sample + order) % 2 != 0;
            if (refresh) {
                const auto tint = sample % 2 ? Vec3{1, 1, 1} : Vec3{0.5f, 1, 1};
                for (std::size_t slot = 0; slot < kCount; ++slot) {
                    mesh->SetColorAt(slot, tint);
                }
            }
            const auto start = Clock::now();
            const auto image = renderer.RenderToImage(view, kSize);
            auto& timings = refresh ? refreshed : elapsed;
            timings[sample] = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            if (image.pixels_ != reference.pixels_ ||
                renderer.LastMeshInstanceStats().uploaded_bytes_ != (refresh ? stats.reused_bytes_ : 0)) {
                throw std::runtime_error("Changing instance uploads changed the dense Morph workload");
            }
        }
    }
    std::ranges::sort(elapsed);
    std::ranges::sort(refreshed);
    Detail::Compositor planner;
    std::array<double, kSamples> planning{};
    static_cast<void>(planner.Build(view, kSize, 1, {}));
    planner.Finish(false);
    for (auto& duration : planning) {
        const auto start = Clock::now();
        const auto count = planner.Build(view, kSize, 1, {}).draws_.size();
        planner.Finish(false);
        duration = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (count != kCount) {
            throw std::runtime_error("Dense Morph grid lost instance packets during planning");
        }
    }
    std::ranges::sort(planning);
    std::cout << "Dense Morph grid " << kCount << " placements, " << stats.draw_calls_
              << " native draws, 384x256 render + readback p50 " << elapsed[kSamples / 2]
              << " ms, " << kSamples << " samples\n  native CPU planning p50 "
              << planning[kSamples / 2] << " ms for " << kCount << " packets\n"
              << "  native instance bytes uploaded " << stats.uploaded_bytes_
              << ", reused " << stats.reused_bytes_ << " (cold " << cold.uploaded_bytes_ << ")\n"
              << "  same pixels with forced refresh p50 " << refreshed[kSamples / 2] << " ms\n";

    // Independent queued View writes must retain their own placement data through composition.
    renderer.UpdateView(view, kSize);
    mesh->SetMorphWeight(0, -1);
    const SceneView shiftedView{scene, camera};
    renderer.UpdateView(shiftedView, kSize);
    const auto original = renderer.ComposeToImage(view, kSize);
    const auto shifted  = renderer.ComposeToImage(shiftedView, kSize);
    const auto direct   = renderer.RenderToImage(shiftedView, kSize);
    if (original.pixels_ != reference.pixels_ || shifted.pixels_ != direct.pixels_ ||
        shifted.pixels_ == original.pixels_) {
        throw std::runtime_error("Queued dense Morph views did not retain their own instance data");
    }
    return reference;
}

/**
 * @brief Compare a full redraw with composing the same retained pixels before synchronous export.
 * @param options Backend and EGL settings for the profiling device.
 * @return Validated full-scene capture in linear color.
 */
Image ProfileDenseMorphs(const IsolatedOptions& options) {
    using Detail::ReadbackProfile;
    using Clock = ReadbackProfile::Clock;
    constexpr Color kClear{0.0625f, 0.125f, 0.25f, 1};
    constexpr unsigned kWarm = 4;
    constexpr unsigned kSamples = 24;
    auto profileOptions = options;
    profileOptions.enable_gpu_timing_ = true;
    const auto device = Detail::MakeDevice(profileOptions);
    Detail::Compositor planner;
    Scene scene;
    scene.Add(BuildDenseMorphGrid());
    OrthographicCamera camera{-6, 6, 4, -4, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};

    // Render both modes through the same attachment plan and keep timings independent of QA.
    const auto capture = [&](bool update, ReadbackProfile& profile, double& planning) {
        const auto start = Clock::now();
        const auto& frame = planner.Build(view, kDenseSize, 1, kClear, {}, update);
        planning = ReadbackProfile::Elapsed(start);
        auto image = device->Readback(frame, &profile);
        const auto& stats = frame.mesh_instance_stats_;
        if (stats.draw_calls_ != unsigned(update) ||
            stats.placements_ != (update ? kDenseCount : 0)) {
            throw std::runtime_error("Readback profiling did not preserve the requested workload");
        }
        planner.Finish(true);
        return image;
    };
    ReadbackProfile warmup;
    double ignored = 0;
    const auto reference = capture(true, warmup, ignored);
    for (unsigned index = 1; index < kWarm; ++index) {
        static_cast<void>(capture(true, warmup, ignored));
    }

    // Alternate modes so the shorter retained transfer does not systematically run colder.
    std::array<std::array<std::vector<double>, 5>, 2> samples;
    for (unsigned index = 0; index < kSamples; ++index) {
        for (unsigned order = 0; order < 2; ++order) {
            const auto mode = (index + order) % 2;
            ReadbackProfile profile;
            double planning;
            const auto start = Clock::now();
            const auto image = capture(mode == 0, profile, planning);
            const auto wall = ReadbackProfile::Elapsed(start);
            if (image.pixels_ != reference.pixels_) {
                throw std::runtime_error("Readback profiling changed the reference pixels");
            }
            auto& [plan, encode, gpu, complete, elapsed] = samples[mode];
            plan.push_back(planning);
            encode.push_back(profile.encode_ms_);
            if (profile.gpu_render_ms_) {
                gpu.push_back(*profile.gpu_render_ms_);
            }
            complete.push_back(profile.complete_ms_);
            elapsed.push_back(wall);
        }
    }
    // Completion includes waiting for the GPU, so it cannot be added to the GPU interval.
    constexpr std::array labels{"CPU plan", "CPU encode", "GPU render", "CPU completion", "wall"};
    for (unsigned mode = 0; mode < samples.size(); ++mode) {
        std::cout << "Dense Morph profile " << (mode == 0 ? "full redraw" : "retained composition")
                  << '\n';
        for (unsigned phase = 0; phase < labels.size(); ++phase) {
            auto& times = samples[mode][phase];
            std::cout << "  " << labels[phase] << " p50 ";
            if (times.empty()) {
                std::cout << "unavailable\n";
            } else {
                std::ranges::sort(times);
                std::cout << times[times.size() / 2] << " ms from " << times.size() << " samples\n";
            }
        }
    }
    return reference;
}

}  // namespace XOS::Nerion::test
