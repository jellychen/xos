/**
 * @file batch-guide-fixture.cc
 * @brief Verify heterogeneous placements and caller-provided geometry guides.
 */

#include "batch-guide-fixture.h"

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/renderable/batched-mesh.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/query/raycaster.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Fail with the first observed regression, including in release builds.
 */
void Require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief A non-square raster exposes transposed dimensions and reversed row order.
 */
constexpr PixelSize kSize{128, 64};

/**
 * @brief Create a linear surface whose upper third is closer to the camera.
 */
std::shared_ptr<const Texture> Guide(bool normal) {
    Image image{kSize, {}};
    for (int y = 0; y < kSize.height_; ++y) {
        for (int x = 0; x < kSize.width_; ++x) {
            const bool near = y < 21 && x < 81;
            if (normal) {
                image.pixels_.insert(image.pixels_.end(), {128, 128, 255, 255});
            } else {
                const auto depth = static_cast<std::uint8_t>(near ? 64 : 160);
                image.pixels_.insert(image.pixels_.end(), {depth, 0, 0, 255});
            }
        }
    }
    return std::make_shared<Texture>(std::move(image));
}

}  // namespace

/**
 * @brief Reorder slots, recycle IDs and compare a retained guide against a fresh draw.
 */
Image CaptureBatchGuide(Isolated& renderer) {
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    OrthographicCamera camera{-2, 2, 1, -1, 0.1f, 2.1f};
    camera.position_.z_ = 1.25f;
    SceneView view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    auto batch = scene.CreateChild<BatchedMesh>(3, MeshBasicMaterial{});
    const auto box    = batch->AddGeometry(Geometry::Box());
    const auto sphere = batch->AddGeometry(Geometry::Sphere(0.5f));
    const auto hidden = batch->AddInstance(box);
    const auto left   = batch->AddInstance(box);
    const auto right  = batch->AddInstance(box);
    batch->SetVisibleAt(hidden, false);
    batch->SetColorAt(left, {1, 0, 0});
    batch->SetColorAt(right, {0, 1, 0});
    auto matrix = batch->GetMatrixAt(left);
    matrix[12] = -1;
    batch->SetMatrixAt(left, matrix);
    matrix[12] = 1;
    batch->SetMatrixAt(right, matrix);
    batch->SetGeometryIdAt(right, sphere);
    batch->DeleteInstance(hidden);
    const auto reused = batch->AddInstance(box);
    Require(reused == hidden && batch->InstanceCount() == 3, "Batch ID reuse failed");
    batch->SetVisibleAt(reused, false);
    const auto bounds = SceneBounds::From(scene);
    Require(bounds && bounds->minimum_.x_ < -1.49f && bounds->maximum_.x_ > 1.49f,
            "Batch bounds lost an active instance");
    Raycaster ray;
    ray.SetFromCamera({0.51f, 0.04f}, camera, 2);
    const auto hits = ray.IntersectObject(scene);
    Require(!hits.empty() && hits.front().batch_id_ == right &&
                hits.front().object_ == batch.get() && !hits.front().instance_id_,
            "Picking exposed a private batch slot");
    batch->SetVisibleAt(right, false);
    Require(ray.IntersectObject(*batch, false).empty(), "Hidden batch placement was picked");
    batch->SetVisibleAt(right, true);
    Require(!ray.IntersectObject(*batch, false).empty(), "Non-recursive batch pick failed");

    Image atlas{{kSize.width_, 0}, {}};
    const auto append = [&](const Image& image) {
        atlas.pixels_.insert(atlas.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
        atlas.size_.height_ += kSize.height_;
    };
    const auto first = renderer.RenderToImage(view, kSize);
    const auto offset = [](int x, int y) { return (y * kSize.width_ + x) * 4; };
    Require(first.pixels_[offset(32, 32)] > 240 && first.pixels_[offset(96, 32) + 1] > 240 &&
                first.pixels_[offset(64, 32)] == 0,
            "Batch geometry, tint or visibility differs");
    append(first);
    batch->DeleteGeometry(box);
    batch->Optimize();
    try {
        batch->SetInstanceCount(1);
        throw std::runtime_error("Shrinking discarded a live batch ID");
    } catch (const std::length_error&) {
        Require(batch->MaxInstanceCount() == 3, "Failed resize changed the batch capacity");
    }
    Require(batch->InstanceCount() == 1 && batch->GetGeometryIdAt(right) == sphere,
            "Shape deletion lost an unrelated placement");
    const auto second = renderer.RenderToImage(view, kSize);
    Require(second.pixels_[offset(32, 32)] == 0, "Deleted geometry still renders");
    append(second);

    GtaoOptions options;
    options.SetGBuffer(Guide(false), Guide(true));
    options.radius_      = 1.2f;
    options.thickness_   = 1.0f;
    options.output_      = GtaoOptions::Output::DEPTH;
    view.SetPostEffects({PostEffect::Gtao(options)});
    const auto depth = renderer.RenderToImage(view, kSize);
    Require(std::abs(int(depth.pixels_[offset(5, 4)]) - 191) <= 1 &&
                std::abs(int(depth.pixels_[offset(5, 59)]) - 95) <= 1,
            "GTAO external depth or row order differs");
    append(depth);
    for (const auto mode : {GtaoOptions::Output::NORMAL, GtaoOptions::Output::OCCLUSION,
                            GtaoOptions::Output::DENOISE, GtaoOptions::Output::COMPOSITE}) {
        options.output_ = mode;
        view.SetPostEffects({PostEffect::Gtao(options)});
        const auto frame = renderer.ComposeToImage(view, kSize);
        if (mode == GtaoOptions::Output::NORMAL) {
            Require(frame.pixels_[2] == 255 && std::abs(int(frame.pixels_[0]) - 128) <= 1,
                    "GTAO did not use external normals");
        }
        if (mode == GtaoOptions::Output::OCCLUSION) {
            Require(*std::ranges::min_element(frame.pixels_) < 240,
                    "Imported GTAO surface has no contact occlusion");
        }
        append(frame);
    }
    options.SetGBuffer({}, {});
    options.output_ = GtaoOptions::Output::DEPTH;
    view.SetPostEffects({PostEffect::Gtao(options)});
    const auto restored = renderer.RenderToImage(view, kSize);
    Require(restored.pixels_[0] == 0 && restored.pixels_[offset(96, 32)] > 0,
            "Restoring the geometry guide failed");
    append(restored);
    batch->DeleteInstance(right);
    batch->SetInstanceCount(1);
    batch->Optimize();
    Require(batch->AddInstance(sphere) == 0, "Compaction lost a free batch ID");
    batch->DeleteGeometry(sphere);
    batch->SetGeometrySize(32, 64);
    Require(batch->UnusedVertexCount() == 32 && batch->UnusedIndexCount() == 64,
            "Geometry reservation did not return to the batch");
    options.SetGBuffer({}, Guide(true));
    try {
        static_cast<void>(PostEffect::Gtao(options));
        throw std::runtime_error("GTAO accepted normals without depth");
    } catch (const std::invalid_argument&) {
        /*
         * Reject incomplete guides before recording any GPU work.
         */
    }
    /*
     * Grow past the culling threshold. Only the first instance stays in view,
     * so copying default slots instead of the edited prefix will change the frame.
     */
    view.SetPostEffects({});
    batch->SetInstanceCount(1024);
    const auto cube = Geometry::Box();
    batch->SetGeometrySize(cube->Vertices().size(), cube->Indices().size());
    const auto shape = batch->AddGeometry(cube);
    Require(batch->UnusedVertexCount() == 0 && batch->UnusedIndexCount() == 0,
            "Batch geometry budget mismatch");
    const auto firstId = batch->AddInstance(shape);
    batch->SetColorAt(firstId, {0, 0, 1});
    matrix[12] = -1;
    batch->SetMatrixAt(firstId, matrix);
    for (int i = 1; i < 513; ++i) {
        const auto id = batch->AddInstance(shape);
        matrix[12] = 10.0f + static_cast<float>(i);
        batch->SetMatrixAt(id, matrix);
    }
    batch->Optimize();
    const auto grown = renderer.RenderToImage(view, kSize);
    Require(grown.pixels_[offset(32, 32) + 2] == 255 && grown.pixels_[offset(64, 32)] == 0,
            "Growing or compacting the batch lost placement data");
    batch->DeleteGeometry(shape);
    Require(batch->InstanceCount() == 0, "Deleting a group leaked live IDs");
    return atlas;
}

}  // namespace XOS::Nerion::test
