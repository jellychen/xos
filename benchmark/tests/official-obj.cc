/**
 * @file official-obj.cc
 * @brief Match the stock Wavefront model, imported MTL and orbiting camera light.
 */

#include "official-obj.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/point.h"
#include "../../components/nerion/scene/scene.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Provide the loaded scene and the same orbit input to captures and timing.
 * @param model Original OBJ file with its relative material library.
 * @param render Consumes the View and a callable that sets a one-based camera tick.
 * @return Capture or timing result produced while the scene is alive.
 */
auto WithObj(const std::filesystem::path& model, const auto& render) {
    const auto asset = ModelLoader{}.Load(model);
    if (!asset.scene_ || asset.scene_->Children().empty()) {
        throw std::runtime_error("The official Wavefront model did not load");
    }
    Scene scene;
    scene.SetMsaaSamples(4);
    scene.mirrored_msaa_ = true;
    asset.scene_->position_.y_ = -0.95f;
    asset.scene_->scale_.Set(0.01f, 0.01f, 0.01f);
    scene.Add(asset.scene_);

    // The point source is attached to the stock camera and follows its eye around the model.
    scene.CreateChild<AmbientLight>();
    const auto light = scene.CreateChild<PointLight>(Color{1, 1, 1, 1}, 15);
    PerspectiveCamera camera{45, 0.1f, 20};
    const SceneView   view{scene, camera};
    return render(view, [&](unsigned frame) {
        const auto angle = (frame - 1) * 0.0025;
        camera.position_.Set(static_cast<float>(2.5 * std::sin(angle)), 0,
                             static_cast<float>(2.5 * std::cos(angle)));
        camera.LookAt(0, 0, 0);
        light->position_ = camera.position_;
    });
}

}  // namespace

/**
 * @brief Render the selected poses with the original canvas color transform.
 * @param renderer Device used to read back the selected frames.
 * @param model Source Wavefront model.
 * @return RGB comparison sheet in the standard capture order.
 */
Image CaptureOfficialObj(Isolated& renderer, const std::filesystem::path& model) {
    return WithObj(model, [&](const SceneView& view, const auto& pose) {
        return CaptureOfficialFrames(
            renderer, view, pose, kOfficialCaptureFrames, OutputTransform::DisplaySrgb(), true);
    });
}

/**
 * @brief Measure the same camera and point light updates without a pixel readback.
 * @param options Native graphics device configuration.
 * @param model Source Wavefront model.
 */
void BenchmarkOfficialObj(const IsolatedOptions& options, const std::filesystem::path& model) {
    WithObj(model, [&](const SceneView& view, const auto& pose) {
        BenchmarkOfficialFrames(options, view, pose, OutputTransform::DisplaySrgb(), {}, true);
    });
}

}  // namespace XOS::Nerion::test
