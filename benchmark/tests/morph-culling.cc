/**
 * @file morph-culling.cc
 * @brief Regress animated triangle bounds and measure sparse native instance submissions.
 */

#include "morph-culling.h"

#include "nerion/compositor/compositor.h"
#include "nerion/isolated.h"
#include "nerion/renderable/instanced-mesh.h"
#include "nerion/scene/camera/orthographic.h"
#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/group.h"
#include "nerion/scene/light/directional.h"
#include "nerion/scene/material/normal.h"
#include "nerion/scene/material/phong.h"
#include "nerion/scene/scene.h"
#include "../../components/nerion/adapter/backend/gles/shader/mesh-instances.h"
#include "../../components/nerion/adapter/compact-raster-instance.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/morph-deltas.h"
#include "../../components/nerion/adapter/raster-instance.h"
#include "../../components/nerion/scene/instance-culling.h"
#include "../../components/nerion/scene/instance-range-frustum.h"
#include "../../components/nerion/scene/object-transform.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <tuple>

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
 * @brief Render a public Mesh before and after editing its submitted geometry and material.
 * @param renderer Device used to check buffer replacement through the ordinary Scene entry point.
 */
void VerifyMeshEditCapture(Isolated& renderer) {
    constexpr PixelSize kSize{64, 64};
    Scene               scene;
    const auto          geometry = Geometry::Plane();
    const auto          material = std::make_shared<MeshMaterial>(MeshBasicMaterial{
                 {1, 0, 0, 1}
    });
    const auto          mesh     = std::make_shared<Mesh>(geometry, material);
    mesh->cast_shadow_           = true;
    mesh->receive_shadow_        = true;
    scene.Add(mesh);
    OrthographicCamera camera{-2, 2, 2, -2, 0.1f, 20};
    camera.position_.z_ = 4;
    ConfigureCapture(renderer);
    const auto original = renderer.RenderToImage(scene, camera, kSize);
    auto vertices = std::vector<Vertex>{geometry->Vertices().begin(), geometry->Vertices().end()};
    for (auto& vertex : vertices) {
        vertex.position_.x_ += 1;
    }
    mesh->SetVertices(vertices);
    material->color_ = {0, 0, 1, 1};
    mesh->SetOpacity(0.5f);
    const std::weak_ptr<const Geometry> editedLifetime = mesh->GetGeometry();
    const auto                          edited = renderer.RenderToImage(scene, camera, kSize);
    const auto                          pixel  = [](const Image& image, unsigned x, unsigned y) {
        const auto  first = 4 * (y * image.size_.width_ + x);
        const auto& bytes = image.pixels_;
        return std::array{bytes[first], bytes[first + 1], bytes[first + 2]};
    };
    const auto before = pixel(original, 32, 32);
    const auto after  = pixel(edited, 48, 32);
    if (before[0] < 250 || after[2] < 150 || after[2] > 170 ||
        pixel(edited, 32, 32) != pixel(original, 48, 32)) {
        throw std::runtime_error("The renderer did not use the edited mesh vertices and opacity");
    }
    mesh->SetGeometry(geometry);
    const auto restored = renderer.RenderToImage(scene, camera, kSize);
    if (pixel(restored, 32, 32) != after || !editedLifetime.expired()) {
        throw std::runtime_error("Replacing geometry lost material edits or retained old geometry");
    }
    scene.SetOverrideMaterial(
        MeshBasicMaterial{
            {0, 1, 0, 1}
    });
    const auto overridden     = renderer.RenderToImage(scene, camera, kSize);
    material->allow_override_ = false;
    const auto optedOut       = renderer.RenderToImage(scene, camera, kSize);
    material->allow_override_ = true;
    scene.ClearOverrideMaterial();
    const auto authored = renderer.RenderToImage(scene, camera, kSize);
    mesh->visible_      = false;
    const auto hidden   = renderer.RenderToImage(scene, camera, kSize);
    if (pixel(overridden, 32, 32)[1] <= after[1] || optedOut.pixels_ != restored.pixels_ ||
        authored.pixels_ != restored.pixels_ || pixel(hidden, 32, 32) != pixel(hidden, 0, 0)) {
        throw std::runtime_error(
            "Scene material override or Mesh visibility changed the authored state");
    }
}

/**
 * @brief Generate the same indexed 16 by 16 panel used by Three.js PlaneGeometry.
 * @return Tessellated panel with one relative translation target.
 */
std::shared_ptr<const Geometry> BuildBenchmarkPanel() {
    constexpr unsigned         kSegments = 16;
    constexpr unsigned         kRow      = kSegments + 1;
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

    // A bulk edit touches both sides of the 384-slot leaf boundary. A failure in its
    // final matrix must leave the first slot, shared storage and cached bounds intact.
    constexpr std::size_t kBoundary = 383;
    const std::array original{
        mesh->GetMatrixAt(kBoundary), mesh->GetMatrixAt(kBoundary + 1)};
    auto replacement = original;
    replacement[0][12] = -0.7f;
    replacement[1][12] = std::numeric_limits<float>::infinity();
    bool rejected = false;
    try {
        mesh->SetMatrices(replacement, kBoundary);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || mesh->GetMatrixAt(kBoundary) != original[0]) {
        throw std::runtime_error("A rejected bulk update left a partially edited instance range");
    }
    replacement[1][12] = 0.7f;
    rejected = false;
    const auto last = mesh->GetMatrixAt(kCapacity - 1);
    try {
        mesh->SetMatrices(replacement, kCapacity - 1);
    } catch (const std::out_of_range&) {
        rejected = true;
    }
    if (!rejected || mesh->GetMatrixAt(kCapacity - 1) != last) {
        throw std::runtime_error("An overflowing bulk update changed the last instance");
    }
    mesh->SetMatrices(replacement, kBoundary);
    check(132);
    if (data->Instances()[kBoundary].matrix_ != original[0] ||
        data->Instances()[kBoundary + 1].matrix_ != original[1]) {
        throw std::runtime_error("A bulk update mutated shared instance data");
    }
    mesh->SetMatrices(original, kBoundary);
    check(130);

    // Update an entire warm leaf and the short final leaf. Keep the final Morph override at
    // its authored origin. Parents must widen and shrink without dropping either edit.
    std::array<Vec3, 128> wholeLeaf;
    wholeLeaf.fill({0, 0.5f, 0});
    std::array<Vec3, 5> shortLeaf;
    shortLeaf.fill({0, 0.5f, 0});
    shortLeaf.back().x_ = 12;
    mesh->SetTranslations(wholeLeaf, 256);
    mesh->SetTranslations(shortLeaf, 512);
    check(130 + wholeLeaf.size() + shortLeaf.size() - 1);
    wholeLeaf.fill({12, 0.5f, 0});
    shortLeaf.fill({12, 0.5f, 0});
    mesh->SetTranslations(wholeLeaf, 256);
    mesh->SetTranslations(shortLeaf, 512);
    check(130);

    // Warm both leaves before moving their origins. A rejected edit cannot mutate either leaf.
    const std::array oldOrigins{
        Vec3{original[0][12], original[0][13], original[0][14]},
        Vec3{original[1][12], original[1][13], original[1][14]}};
    auto newOrigins = oldOrigins;
    newOrigins[0].x_ = -0.7f;
    newOrigins[1].x_ = std::numeric_limits<float>::quiet_NaN();
    rejected = false;
    try {
        mesh->SetTranslations(newOrigins, kBoundary);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || mesh->GetMatrixAt(kBoundary) != original[0]) {
        throw std::runtime_error("A rejected translation changed a previously published slot");
    }
    newOrigins[1].x_ = 0.7f;
    mesh->SetTranslations(newOrigins, kBoundary);
    check(132);
    if (mesh->GetMatrixAt(kBoundary) != replacement[0] ||
        mesh->GetMatrixAt(kBoundary + 1) != replacement[1]) {
        throw std::runtime_error("Translation updates changed an instance's authored basis");
    }

    // A translation cannot downgrade a pending basis edit in the same leaf before culling.
    auto stretched = replacement[1];
    stretched[0] = -24;
    mesh->SetMatrixAt(kBoundary + 1, stretched);
    mesh->SetTranslations(oldOrigins, kBoundary);
    check(131);
    mesh->SetMatrices(original, kBoundary);
    check(130);

    // Move two more slots in the previously excluded warm leaf.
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
 * @brief Compare patched instance records with a clean pack after origin and basis edits.
 */
void VerifyInstanceOriginPatch() {
    using namespace Detail;
    Draw draw;
    draw.model_     = Matrix{1};
    draw.transform_ = Matrix{1};
    std::array<std::byte, sizeof(RasterInstance)> kept{};
    std::array<std::byte, sizeof(RasterInstance)> rebuilt{};
    static_cast<void>(StoreRasterInstance(draw, 0, kept.data(), false));

    // Only the clip transform and model origin change when the placement moves.
    draw.model_[3].x     = 2;
    draw.transform_[3].x = 0.25f;
    std::size_t attributes{};
    const auto moved = StoreRasterInstance(draw, 0, kept.data(), true, &attributes);
    static_cast<void>(StoreRasterInstance(draw, 0, rebuilt.data(), false));
    if (kept != rebuilt || attributes != sizeof(glm::vec4) ||
        moved != sizeof(Matrix) + sizeof(glm::vec4)) {
        throw std::runtime_error("A translated placement repacked its unchanged normal basis");
    }

    // A mirrored basis changes both the inverse transpose and the orientation lane.
    draw.model_[0].x = -2;
    const auto mirrored = StoreRasterInstance(draw, 0, kept.data(), true);
    static_cast<void>(StoreRasterInstance(draw, 0, rebuilt.data(), false));
    if (kept != rebuilt || mirrored != sizeof(RasterInstance)) {
        throw std::runtime_error("A basis change left stale native normal or facing data");
    }
}

/**
 * @brief Compare translated boxes on either side of all six padded clip planes.
 */
void VerifySharedFrustumEdges() {
    constexpr PixelSize      kSize{96, 96};
    constexpr float          kLateral = 1.5f + 2.0f / kSize.width_;
    constexpr std::array     kFaces{-kLateral, kLateral, -kLateral, kLateral, -0.5f, 1.5f};
    constexpr float          kUlp = std::numeric_limits<float>::epsilon();
    constexpr std::array     kOffsets{-0.001f, -4 * kUlp, 0.0f, 4 * kUlp, 0.001f};
    constexpr GeometryBounds kBounds{
        {-0.5f, -0.5f, -0.5f},
        {0.5f, 0.5f, 0.5f},
        {}
    };
    const Detail::Matrix               identity{1};
    const Detail::CameraFrustum        frustum{identity, kSize};
    const MeshInstance                 reference;
    const Detail::InstanceRangeFrustum range{identity, reference, kBounds, frustum};

    // The small offsets straddle the roundoff guard. The wider offsets prove that both sides
    // are tested without turning the comparison into an all-visible fixture.
    for (std::size_t face = 0; face < kFaces.size(); ++face) {
        std::size_t visible = 0;
        for (float offset : kOffsets) {
            auto instance                   = reference;
            instance.matrix_[14]            = 0.5f;
            instance.matrix_[12 + face / 2] = kFaces[face] + offset;
            const auto     full             = identity * glm::make_mat4(instance.matrix_.data());
            const bool     expected         = !frustum.Excludes(kBounds, full);
            Detail::Matrix model;
            if (range.Resolve(instance, model) != expected ||
                (expected && std::memcmp(&model, &full, sizeof(model)) != 0)) {
                throw std::runtime_error("Shared culling changed coverage at a clip plane");
            }
            visible += expected;
        }
        if (visible == 0 || visible == kOffsets.size()) {
            throw std::runtime_error("Shared clip-plane fixture did not straddle its boundary");
        }
    }
}

/**
 * @brief Check world and clip transforms against full GLM products in authored slot order.
 */
void VerifyInstanceProjectionBases() {
    constexpr std::size_t kCount = 4608;
    constexpr PixelSize   kSize{96, 96};
    const auto            plane = Geometry::Plane(0.1f, 0.1f);
    Scene                 scene;
    const auto            parent = scene.CreateChild<Group>();
    parent->position_.Set(-0.31f, 0.19f, -0.4f);
    parent->rotation_.Set(0.13f, -0.34f, 0.29f);
    parent->scale_.Set(1.7f, 0.56f, 1.18f);
    const auto mesh = parent->CreateChild<InstancedMesh>(plane, MeshBasicMaterial{}, kCount);
    const auto outside = [](std::size_t slot) {
        return slot % Detail::InstanceBoundsIndex::leaf_capacity_ == 0;
    };
    for (std::size_t slot = 0; slot < kCount; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        // Many placements share this sheared basis. Some require the complete transform.
        matrix[0] = slot % 47 == 13 ? -0.75f : 0.75f;
        matrix[4] = 0.2f;
        matrix[9] = slot % 23 == 7 ? -0.0f : 0.0f;
        matrix[5] = 1.15f;
        matrix[12] = outside(slot) ? 160.0f : 0.01f * (float(slot % 83) - 41.0f);
        matrix[13] = 0.016f * (float(slot % 37) - 18.0f);
        matrix[14] = 0.008f * (float(slot % 53) - 26.0f);
        mesh->SetMatrixAt(slot, matrix);
    }

    PerspectiveCamera camera{55, 0.1f, 80};
    camera.position_.Set(2.7f, 3.1f, 8.7f);
    camera.LookAt(0.25f, -0.11f, -0.2f);
    const SceneView view{scene, camera};
    const auto         world  = Detail::WorldTransform(*mesh);
    const auto         bounds = *plane->LocalBounds();
    Detail::Compositor planner;
    for (const bool cull : {false, true}) {
        // The distant placement in every leaf also exercises compacted slot order.
        mesh->frustum_culled_                  = cull;
        const auto&                 frame      = planner.Build(view, kSize, 1, {});
        const auto&                 projection = frame.lighting_.front().world_to_clip_;
        const Detail::CameraFrustum frustum{projection, kSize};
        std::size_t                 next = 0;
        for (std::size_t slot = 0; slot < kCount; ++slot) {
            const auto source        = mesh->GetMatrixAt(slot);
            const auto expectedModel = world * glm::make_mat4(source.data());
            // Check both culling paths against the full model test, including mixed bases.
            if (cull && frustum.Excludes(bounds, expectedModel)) {
                continue;
            }
            const auto  expectedClip = projection * expectedModel;
            const auto& draw         = frame.draws_.at(next++);
            if (std::memcmp(&draw.model_, &expectedModel, sizeof(expectedModel)) != 0 ||
                std::memcmp(&draw.transform_, &expectedClip, sizeof(expectedClip)) != 0) {
                throw std::runtime_error(
                    "Shared instance basis changed world or clip matrix at slot " +
                    std::to_string(slot));
            }
        }
        if (next != frame.draws_.size()) {
            throw std::runtime_error("Shared instance projection changed the visible slots");
        }
        planner.Finish(false);
    }

    // Restore a common basis and ensure backend caps still split the verified run correctly.
    mesh->frustum_culled_ = false;
    auto basis = mesh->GetMatrixAt(0);
    std::vector<std::array<float, 16>> uniform;
    uniform.reserve(kCount);
    for (std::size_t slot = 0; slot < kCount; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        std::ranges::copy_n(basis.begin(), 12, matrix.begin());
        uniform.push_back(matrix);
    }
    mesh->SetMatrices(uniform);
    const auto& rigid = planner.Build(view, kSize, 1, {}).draws_;
    constexpr std::size_t kCap = 997;
    if (rigid.size() != kCount || rigid.front().rigid_instance_run_ < 2) {
        throw std::runtime_error("Shared projection did not certify a rigid instance range");
    }
    for (std::size_t index = 0; index < rigid.size(); index += kCap) {
        const auto remaining = std::span{rigid}.subspan(index);
        if (Detail::RasterInstanceCount(remaining, kCap) != std::min(kCap, remaining.size())) {
            throw std::runtime_error("A verified run crossed a native batch limit");
        }
    }
    planner.Finish(false);

    // Changing only one basis must invalidate the proof before the next frame is encoded.
    constexpr std::size_t kReflection = kCount / 2;
    auto reflected = uniform[kReflection];
    reflected[0] = -reflected[0];
    mesh->SetMatrixAt(kReflection, reflected);
    const auto& mixed = planner.Build(view, kSize, 1, {}).draws_;
    const auto draws = std::span{mixed};
    const bool split = Detail::RasterInstanceCount(draws, kCount) == kReflection &&
                       Detail::RasterInstanceCount(draws.subspan(kReflection), kCount) == 1;
    planner.Finish(false);
    if (!split) {
        throw std::runtime_error("A mirrored placement was merged with the previous winding");
    }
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
    const auto bindPose = Geometry::Snapshot(source);
    if (cached == bindPose ||
        first.draws_[kOverride].geometry_ != bindPose || first.draws_[kCount].geometry_ != cached ||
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
    if (hashed.draws_.front().geometry_ != bindPose || hashed.draws_.front().Morph().empty()) {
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
 * @param count Active slots. The larger fixture exceeds the GLES uniform-block limit.
 * @param columns Number of distinct placements per grid row.
 */
void VerifyRetainedInstanceRecords(Isolated& renderer, std::size_t count, std::size_t columns) {
    constexpr PixelSize kSize{128, 96};
    const auto          rows = (count + columns - 1) / columns;
    const MeshBasicMaterial material{{1, 0.75f, 0.5f, 1}};
    const auto mesh = std::make_shared<InstancedMesh>(BuildBenchmarkPanel(), material, count);
    for (std::size_t slot = 0; slot < count; ++slot) {
        auto matrix = mesh->GetMatrixAt(slot);
        matrix[12]  = float(slot % columns) - 0.5f * float(columns - 1);
        matrix[13]  = float(slot / columns) - 0.5f * float(rows - 1);
        mesh->SetMatrixAt(slot, matrix);
    }
    Scene scene;
    scene.Add(mesh);
    const auto         halfWidth  = 0.5f * float(columns) + 1;
    const auto         halfHeight = 0.5f * float(rows) + 1;
    OrthographicCamera camera{-halfWidth, halfWidth, halfHeight, -halfHeight, 0.1f, 20};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    ConfigureCapture(renderer);
    mesh->SetMorphWeight(0, 0.5f);
    const auto draw      = [&] { return renderer.RenderToImage(view, kSize); };
    const auto image     = draw();
    const auto steady    = draw();
    const auto unchanged = renderer.LastMeshInstanceStats();
    if (steady.pixels_ != image.pixels_ || unchanged.uploaded_bytes_ || !unchanged.reused_bytes_) {
        throw std::runtime_error("An unchanged mesh rewrote its native instance stream");
    }

    // The packed offset and count are unchanged even though the separate influence data differs.
    mesh->SetMorphWeight(0, -0.5f);
    const auto morphed  = draw();
    const auto poseOnly = renderer.LastMeshInstanceStats();
    if (morphed.pixels_ == image.pixels_ || poseOnly.uploaded_bytes_ ||
        poseOnly.reused_bytes_ != unchanged.reused_bytes_) {
        throw std::runtime_error(
            "A coefficient edit reuploaded instances or left stale Morph pixels");
    }
    mesh->SetMorphWeight(0, 0.5f);
    if (draw().pixels_ != image.pixels_) {
        throw std::runtime_error("Restoring the pose changed the retained mesh");
    }

    // Change RGB in the last texture row without moving the camera or any instance.
    mesh->SetColorAt(count - 1, {0.25f, 1, 1});
    const auto tinted   = draw();
    const auto tintOnly = renderer.LastMeshInstanceStats();
    if (tinted.pixels_ == image.pixels_ || tinted.pixels_ == morphed.pixels_ ||
        !tintOnly.uploaded_bytes_) {
        throw std::runtime_error("A tint-only edit lost the color change in its last instance");
    }
    if (renderer.GetBackend() == Backend::GLES && count > 512 && tintOnly.reused_bytes_) {
        // When the fence permits a patch, earlier rows and clip matrices must stay resident.
        const auto tail    = 1 + (count - 1) % Detail::kGlesInstanceRow;
        const bool compact = tintOnly.uploaded_bytes_ + tintOnly.reused_bytes_ ==
                             count * sizeof(Detail::CompactRasterInstance);
        const auto attributeBytes = compact
                                        ? 2 * sizeof(glm::vec4)
                                        : sizeof(Detail::RasterInstance) - sizeof(Detail::Matrix);
        if (tintOnly.uploaded_bytes_ != tail * attributeBytes) {
            throw std::runtime_error("A tint edit reuploaded GLES clip matrices or earlier rows");
        }
    }
    mesh->SetColorAt(count - 1, {1, 1, 1});

    // Edit the first slot's own matrix and RGB, then shorten and restore the active interval.
    const auto original = mesh->GetMatrixAt(0);
    auto       moved    = original;
    moved[12] += 0.25f;
    mesh->SetMatrixAt(0, moved);
    mesh->SetColorAt(0, {0.25f, 1, 1});
    if (draw().pixels_ == image.pixels_ || !renderer.LastMeshInstanceStats().uploaded_bytes_) {
        throw std::runtime_error("An edited placement read stale GPU instance data");
    }
    mesh->SetMatrixAt(0, original);
    mesh->SetColorAt(0, {1, 1, 1});
    // The last row of the large fixture is partial. Leave a different number of live texels.
    mesh->SetCount(count - 3);
    if (draw().pixels_ == image.pixels_) {
        throw std::runtime_error("A shorter instance prefix still rendered its old tail");
    }
    mesh->SetCount(count);
    if (draw().pixels_ != image.pixels_) {
        throw std::runtime_error("Restoring the full retained prefix changed its pixels");
    }
    camera.position_.x_ = 0.25f;
    camera.LookAt(0.25f, 0, 0);
    const auto movedImage = draw();
    const auto movedStats = renderer.LastMeshInstanceStats();
    if (movedImage.pixels_ == image.pixels_ || !movedStats.uploaded_bytes_) {
        throw std::runtime_error("A moved camera reused instance records with outdated transforms");
    }
    if (renderer.GetBackend() == Backend::GLES && count > 512 && movedStats.reused_bytes_) {
        const bool compact = movedStats.uploaded_bytes_ + movedStats.reused_bytes_ ==
                             count * sizeof(Detail::CompactRasterInstance);
        const auto clipBytes = compact ? sizeof(glm::vec4) : sizeof(Detail::Matrix);
        if (movedStats.uploaded_bytes_ != count * clipBytes) {
            throw std::runtime_error("A camera pan reuploaded nonprojected GLES instance data");
        }
    }
    camera.position_.x_ = 0;
    camera.LookAt(0, 0, 0);
    if (draw().pixels_ != image.pixels_) {
        throw std::runtime_error("Restoring the camera and instance prefix changed the frame");
    }
    const bool vulkan = renderer.GetBackend() == Backend::VULKAN;
    const bool gles   = renderer.GetBackend() == Backend::GLES && count > 512;
    if (!vulkan && !gles && renderer.GetBackend() != Backend::METAL) {
        return;
    }

    // Alpha hashing needs the original vertex positions, so the shared geometry bake cannot
    // remove the live pose from this test.
    mesh->material_.alpha_hash_ = true;
    mesh->material_.fog_        = false;
    const auto posed            = draw();

    // Vary a basis component that does not affect a flat panel or its X-only Morph. This gives
    // an exact full-record reference and primes the slot for a different record stride.
    auto fullBasis = original;
    fullBasis[10]  = 0.75f;
    mesh->SetMatrixAt(0, fullBasis);
    if (draw().pixels_ != posed.pixels_) {
        throw std::runtime_error("The compact pose does not match full placement records");
    }

    // Restore a shared basis with no active Morph in the same reusable frame slot.
    mesh->SetMatrixAt(0, original);
    mesh->SetMorphWeight(0, 0);
    const auto rigid      = draw();
    const auto rigidStats = renderer.LastMeshInstanceStats();
    const auto bytes      = count * sizeof(Detail::CompactRasterInstance) +
                       (vulkan ? sizeof(Detail::RasterInstanceBasis) : 0);
    if (rigidStats.uploaded_bytes_ != bytes) {
        throw std::runtime_error(
            "The shared-basis transition wrote " + std::to_string(rigidStats.uploaded_bytes_) +
            " bytes, expected " + std::to_string(bytes));
    }
    if (rigid.pixels_ == posed.pixels_ || draw().pixels_ != rigid.pixels_) {
        throw std::runtime_error("Switching to the shared basis produced stale instance data");
    }
    const auto reused = renderer.LastMeshInstanceStats();
    if (reused.uploaded_bytes_ || reused.reused_bytes_ != bytes) {
        throw std::runtime_error("An unchanged shared-basis stream was rewritten");
    }

    // Metal and Vulkan retain both origin vectors. GLES updates the affected attribute row.
    mesh->SetColorAt(count - 1, {0.25f, 1, 1});
    const auto rigidTint = draw();
    const auto tintStats = renderer.LastMeshInstanceStats();
    const auto tail      = 1 + (count - 1) % Detail::kGlesInstanceRow;
    const auto tintBytes = gles ? (tintStats.reused_bytes_ ? tail * 2 * sizeof(glm::vec4) : bytes)
                                : sizeof(glm::vec4);
    if (rigidTint.pixels_ == rigid.pixels_ || tintStats.uploaded_bytes_ != tintBytes) {
        throw std::runtime_error("A compact placement edit changed unrelated bytes or was lost");
    }
    mesh->SetColorAt(count - 1, {1, 1, 1});
    mesh->SetMorphWeight(0, 0.5f);
    if (draw().pixels_ != posed.pixels_) {
        throw std::runtime_error("Restoring Morph records changed the shared-basis frame");
    }
    if (gles) {
        // Full and compact textured batches share the unlit program.
        // The next SSAA sample must bind both published layouts with their own clip offset.
        const auto sibling =
            std::make_shared<InstancedMesh>(mesh->GetGeometry(), mesh->material_, count);
        sibling->position_.z_ = 0.5f;
        for (std::size_t slot = 0; slot < count; ++slot) {
            sibling->SetMatrixAt(slot, mesh->GetMatrixAt(slot));
        }
        scene.Add(sibling);
        scene.SetSsaa({.samples_ = 4});
        sibling->SetMatrixAt(0, fullBasis);
        const auto mixed      = draw();
        const auto mixedStats = renderer.LastMeshInstanceStats();

        // Restore the common basis for an exact control that now compacts both batches.
        sibling->SetMatrixAt(0, original);
        if (draw().pixels_ != mixed.pixels_ || mixedStats.placements_ != 8 * count ||
            mixedStats.uploaded_bytes_ + mixedStats.reused_bytes_ !=
                4 * count *
                    (sizeof(Detail::RasterInstance) + sizeof(Detail::CompactRasterInstance))) {
            throw std::runtime_error("Mixing GLES texture layouts changed a repeated sample");
        }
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
    if (count() != 6) {
        throw std::runtime_error("Shadow casters must stay culled when the camera has no receiver");
    }

    // A visible receiver makes the light pass necessary. Verify its own draw count separately
    // so temporarily retaining offscreen casters cannot reintroduce camera overdraw.
    const auto receiver = std::make_shared<Mesh>(Geometry::Plane(4, 4), MeshPhongMaterial{});
    receiver->position_.z_  = -0.5f;
    receiver->receive_shadow_ = true;
    scene.Add(receiver);
    const auto& planned = planner.Build(view, kSize, 1, {});
    const bool keptCasters = std::ranges::any_of(planned.passes_, [](const auto& pass) {
        const auto* draw = std::get_if<Detail::DrawPass>(&pass);
        return draw && draw->count_ == 7 && draw->shadows_ &&
               draw->shadows_->casters_.size() == 12 && draw->shadows_->standalone_count_ == 6;
    });
    planner.Finish(false);
    if (!keptCasters) {
        throw std::runtime_error("Camera culling dropped potential offscreen shadow casters");
    }

    /*
     * Geometry rejects nonfinite streams before upload, even at zero weight.
     * Exercise that boundary separately from overflow during pose evaluation.
     */
    relative.positions_.front().x_ = std::numeric_limits<float>::infinity();
    try {
        const Geometry invalid{
            std::vector<Vertex>{vertices.begin(), vertices.end()},
            std::vector<std::uint32_t>{indices.begin(), indices.end()},
            std::vector<SkinVertex>{},
            std::vector{relative}
        };
        throw std::runtime_error("An infinite morph delta entered the geometry stream");
    } catch (const std::invalid_argument&) {
        /*
         * A malformed position must be rejected before it can reach a device.
         */
    }

    /*
     * Finite inputs can still overflow the GPU's float arithmetic. Dormant
     * targets keep the base bounds, while an unbounded pose must remain visible.
     */
    relative.positions_.front().x_ = std::numeric_limits<float>::max();
    const Geometry uncertain{
        std::vector<Vertex>{vertices.begin(), vertices.end()},
        std::vector<std::uint32_t>{indices.begin(), indices.end()},
        std::vector<SkinVertex>{},
        std::vector{std::move(relative)}
    };
    if (!uncertain.TriangleBoundsForMorph(std::array{0.0f}) ||
        uncertain.TriangleBoundsForMorph(std::array{2.0f})) {
        throw std::runtime_error("Active unbounded morph deltas must keep camera coverage");
    }
    VerifyInstanceRanges(renderer);
    VerifyMeshEditCapture(renderer);
    VerifyInstanceOriginPatch();
    VerifySharedFrustumEdges();
    VerifyInstanceProjectionBases();
    VerifySharedMorphBake(renderer);
    VerifyRetainedInstanceRecords(renderer, 48, 8);
    VerifyRetainedInstanceRecords(renderer, 517, 32);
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
    // Normal debug output ignores instance RGB, so change each tint without altering the
    // camera, animation, vertex workload or rendered pixels.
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
            auto&      timings = refresh ? refreshed : elapsed;
            timings[sample] =
                std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            const auto packed = renderer.LastMeshInstanceStats();
            if (image.pixels_ != reference.pixels_ || (packed.uploaded_bytes_ != 0) != refresh ||
                packed.uploaded_bytes_ + packed.reused_bytes_ != stats.reused_bytes_) {
                throw std::runtime_error(
                    "Changing instance uploads changed the dense Morph workload");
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
    std::cout << "Recorded draw packet " << sizeof(Detail::Draw) << " bytes\n";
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

    // Replay a moving camera without pixel transfer, using the same sequence as r187.
    constexpr unsigned kFrameWarmup  = 7;
    constexpr unsigned kFrameSamples = 100;
    const auto         complete      = [&](unsigned index, std::size_t* uploaded = nullptr,
                                   Detail::OffscreenCompletionProfile* profile = nullptr,
                                   double* planning = nullptr) {
        const auto start    = Clock::now();
        camera.position_.x_ = (static_cast<float>(index % 16) - 8.0f) / 1024.0f;
        camera.LookAt(camera.position_.x_, 0, 0);
        const auto& frame = planner.Build(view, kDenseSize, 1, kClear, {});
        if (planning) {
            *planning = ReadbackProfile::Elapsed(start);
        }
        device->RenderOffscreenAndWait(frame, profile);
        planner.Finish(true);
        const auto elapsed = ReadbackProfile::Elapsed(start);
        // Check the submitted workload and collect upload counters outside the timed interval.
        if (frame.mesh_instance_stats_.placements_ != kDenseCount) {
            throw std::runtime_error("The moving camera did not submit the full dense grid");
        }
        if (uploaded) {
            *uploaded = frame.mesh_instance_stats_.uploaded_bytes_;
        }
        return elapsed;
    };
    for (unsigned index = 0; index < kFrameWarmup; ++index) {
        static_cast<void>(complete(index));
    }
    std::array<double, kFrameSamples>      frameTimes{};
    std::array<std::size_t, kFrameSamples> instanceUploads{};
    for (unsigned index = 0; index < frameTimes.size(); ++index) {
        frameTimes[index] = complete(index, &instanceUploads[index]);
    }
    std::ranges::sort(frameTimes);
    std::cout << "Update to GPU completion p50 " << frameTimes[kFrameSamples / 2 - 1] << " ms, p95 "
              << frameTimes[kFrameSamples * 95 / 100 - 1] << " ms (" << frameTimes.size()
              << " frames)\n";
    std::ranges::sort(instanceUploads);
    const auto medianUpload = instanceUploads[kFrameSamples / 2 - 1];
    std::cout << "Camera motion instance upload p50 " << medianUpload << " bytes\n";
    // Every frame in this benchmark completes before refreshing the same visible slots.
    if (medianUpload != kDenseCount * sizeof(glm::vec4)) {
        throw std::runtime_error(
            "A completed camera pan did not update exactly one clip origin per instance");
    }

    // Collect matched host and GPU stages separately so the comparison above pays no query cost.
    using Phases = std::tuple<double, double, Detail::OffscreenCompletionProfile>;
    std::array<Phases, kFrameSamples> diagnostic{};
    for (unsigned index = 0; index < diagnostic.size(); ++index) {
        auto& [duration, planning, profile] = diagnostic[index];
        duration = complete(index, nullptr, &profile, &planning);
    }
    std::ranges::sort(diagnostic, {}, [](const auto& sample) { return std::get<0>(sample); });
    for (const unsigned percentile : {50u, 95u}) {
        // Attribute the long frame using its own stage measurements.
        const auto& [duration, planning, profile] =
            diagnostic[diagnostic.size() * percentile / 100 - 1];
        std::cout << "Moving Morph instrumented p" << percentile << " total " << duration
                  << " ms, plan " << planning << " ms, prepare " << profile.prepare_ms_
                  << " ms, encode " << profile.encode_ms_ << " ms, submit " << profile.submit_ms_
                  << " ms, wait " << profile.wait_ms_ << " ms, GPU ";
        if (profile.gpu_render_ms_) {
            std::cout << *profile.gpu_render_ms_ << " ms\n";
        } else {
            std::cout << "unavailable\n";
        }
    }

    // Move the camera by four exact physical pixels after the measured sequence. A stale clip
    // stream or an overwrite in another column would break the translated image.
    constexpr std::size_t kCameraShiftPx = 4;
    constexpr std::size_t kPixelBytes    = 4;
    camera.position_.x_                  = 0.125f;
    camera.LookAt(camera.position_.x_, 0, 0);
    ReadbackProfile shiftedProfile;
    const auto      shifted = capture(true, shiftedProfile, ignored);
    const auto      stride  = std::size_t(kDenseSize.width_) * kPixelBytes;
    const auto      offset  = kCameraShiftPx * kPixelBytes;
    for (std::size_t row = 0; row < std::size_t(kDenseSize.height_); ++row) {
        const auto first = row * stride;
        if (!std::equal(
                shifted.pixels_.data() + first,
                shifted.pixels_.data() + first + stride - offset,
                reference.pixels_.data() + first + offset)) {
            throw std::runtime_error("A moving camera changed dense instance coverage or shading");
        }
    }
    return reference;
}

}  // namespace XOS::Nerion::test
