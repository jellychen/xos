/**
 * @file official-afterimage.cc
 * @brief Run the stock Afterimage effect over the rotating normal-colored box.
 */

#include "official-afterimage.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Carry the stock composer's floating point colors until the final sRGB output.
 */
constexpr OutputTransform kOutput{.srgb_ = true, .linear_hdr_ = true};

/**
 * @brief Construct the single-sample box scene and its persistent history.
 * @param run Receives the configured View and the deterministic rotation update.
 * @return Capture or timing result returned by run.
 */
auto WithAfterimage(const auto& run) {
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};

    // Three.js MeshNormalMaterial draws the view-space normal directly and ignores fog.
    MeshNormalMaterial material;
    material.fog_ = false;
    const auto box = scene.CreateChild<Mesh>(Geometry::Box(150, 150, 150, 2, 2, 2), material);
    PerspectiveCamera camera{70, 1, 1000};
    camera.position_.z_ = 400;
    SceneView view{scene, camera};
    view.SetPostEffects({PostEffect::Afterimage(0.96f)});
    return run(view, [&](unsigned frame) {
        box->rotation_.Set(static_cast<float>(frame * 0.005), static_cast<float>(frame * 0.01), 0);
    });
}

}  // namespace

/**
 * @brief Replay every frame from startup while retaining only the reference ticks.
 * @param renderer Device whose View holds two alternating history images.
 * @return Stacked frames for pixel comparison.
 */
Image CaptureOfficialAfterimage(Isolated& renderer) {
    return WithAfterimage([&](const SceneView& view, const auto& pose) {
        renderer.SetOutputTransform(kOutput);
        Image sheet{{kOfficialCaptureSize.width_, kOfficialCaptureSize.height_ *
                     static_cast<int>(kOfficialCaptureFrames.size())}, {}};
        auto capture = kOfficialCaptureFrames.begin();
        // Intermediate frames advance the same history even though they are omitted from the sheet.
        for (unsigned frame = 1; frame <= kOfficialCaptureFrames.back(); ++frame) {
            pose(frame);
            // The capture entry point applies the temporal pass to the complete image.
            const auto image = renderer.RenderToImage(view, kOfficialCaptureSize);
            if (frame == *capture) {
                sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
                ++capture;
            }
        }
        return sheet;
    });
}

/**
 * @brief Measure both the rotating cube and the history passes.
 * @param options Native graphics device settings.
 */
void BenchmarkOfficialAfterimage(const IsolatedOptions& options) {
    WithAfterimage([&](const SceneView& view, const auto& pose) {
        BenchmarkOfficialFrames(options, view, pose, kOutput);
    });
}

}  // namespace XOS::Nerion::test
