/**
 * @file official-camera-array.cc
 * @brief Reproduce the fixed viewport grid and rotating shadow caster of webgl_camera_array.
 */

#include "official-camera-array.h"
#include "official-frame-sequence.h"
#include "../../components/nerion/scene/camera/array.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/primitive/cylinder.h"
#include "../../components/nerion/scene/primitive/plane.h"
#include "../../components/nerion/scene/scene.h"

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Preserve the original canvas precision until the full grid is encoded.
 * @details A linear UNORM8 child would quantize the dark Phong highlights
 * before the final sRGB transfer, which the original canvas applies once.
 */
constexpr OutputTransform kArrayOutput{.srgb_ = true, .linear_hdr_ = true};

/**
 * @brief Run either fixture mode with the same cameras, scene and frame updates.
 * @param run Capture or measurement consumer for the retained camera group.
 * @return The result of the selected consumer.
 */
auto WithCameraArray(const auto& run) {
    auto scene = std::make_shared<Scene>();
    scene->SetMsaaSamples(1);
    scene->shadows_enabled_ = true;
    scene->shadow_map_size_ = 512;
    ArrayCamera   cameras{scene};
    constexpr int kCount      = 6;
    constexpr int kWidth      = kOfficialCaptureSize.width_;
    constexpr int kHeight     = kOfficialCaptureSize.height_;
    constexpr int kCellWidth  = (kWidth + kCount - 1) / kCount;
    constexpr int kCellHeight = (kHeight + kCount - 1) / kCount;
    /*
     * Match WebGL's floor of the origin and ceiling of the viewport extent.
     * Convert bottom-left to top-left only when assigning the retained view.
     */
    for (int y = 0; y < kCount; ++y) {
        for (int x = 0; x < kCount; ++x) {
            auto lens = std::make_shared<PerspectiveCamera>(40, 0.1f, 10, float(kWidth) / kHeight);
            lens->position_.Set(2.0f * x / kCount - 1, 1 - 2.0f * y / kCount, 3);
            lens->LookAt(0, 0, 0);
            cameras.AddCamera(
                lens,
                {float(x * kWidth / kCount),
                 float(kHeight - y * kHeight / kCount - kCellHeight),
                 kCellWidth,
                 kCellHeight});
        }
    }
    /*
     * Decode authored sRGB colors 0x999999 and 0x000066 to linear light.
     * The directional shadow camera has a five-unit half extent and zoom four.
     */
    constexpr float kGray = 0.31854678f;
    scene->CreateChild<AmbientLight>(Color{kGray, kGray, kGray});
    auto light = scene->CreateChild<DirectionalLight>(Color{1, 1, 1}, 3);
    light->position_.Set(0.5f, 0.5f, 1);
    light->cast_shadow_   = true;
    light->shadow_extent_ = 1.25f;
    MeshPhongMaterial background;
    background.color_ = {0, 0, 0.13286832f};
    auto wall = scene->CreateChild<Mesh>(std::make_shared<PlaneGeometry>(100, 100), background);
    wall->position_.z_    = -1;
    wall->receive_shadow_ = true;
    wall->cast_shadow_    = false;

    MeshPhongMaterial red;
    red.color_ = {1, 0, 0};
    auto cylinder =
        scene->CreateChild<Mesh>(std::make_shared<CylinderGeometry>(0.5f, 0.5f, 1, 32), red);
    cylinder->cast_shadow_    = true;
    cylinder->receive_shadow_ = true;
    return run(cameras, [&](unsigned frame) {
        cylinder->rotation_.Set(0.005f * frame, 0, 0.01f * frame);
    });
}

}  // namespace

/**
 * @brief Use a single sRGB output transform after all 36 child views.
 * @param renderer Backend for the requested frames.
 * @return Stacked captures.
 */
Image CaptureOfficialCameraArray(Isolated& renderer) {
    return WithCameraArray([&](const ArrayCamera& cameras, const auto& pose) {
        return CaptureOfficialFrames(renderer, cameras, pose, kOfficialCaptureFrames, kArrayOutput);
    });
}

/**
 * @brief Submit the same retained cameras without reading pixels during timing.
 * @param options Renderer settings.
 */
void BenchmarkOfficialCameraArray(const IsolatedOptions& options) {
    WithCameraArray([&](const ArrayCamera& cameras, const auto& pose) {
        BenchmarkOfficialFrames(options, cameras, pose, kArrayOutput);
    });
}

}  // namespace XOS::Nerion::test
