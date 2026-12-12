/**
 * @file official-gltf-instancing.cc
 * @brief Render the stock Damaged Helmet with its native glTF placement stream.
 */

#include "official-gltf-instancing.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/asset/gltf/gltf-loader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/scene.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Match the original page's ACES exposure and canvas output.
 */
constexpr auto kOutput = OutputTransform::DisplaySrgb(ToneMapping::ACES_FILMIC);

/**
 * @brief Load the stock external textures, instances and environment before timing.
 * @param examples Directory containing official r187 examples and asset files.
 * @param run Invoked with the loaded View and a callable accepting the next one-based tick.
 * @return Capture or timing result returned by run.
 */
auto WithHelmets(const std::filesystem::path& examples, const auto& run) {
    const auto asset = GLTFLoader{}.Load(
        examples / "models/gltf/DamagedHelmet/glTF-instancing/DamagedHelmetGpuInstancing.gltf",
        GLTFLoader::TextureTransformConvention::THREE_JS_R187);
    if (!asset.scene_ || asset.scene_->Children().empty()) {
        throw std::runtime_error("The official instancing model did not load");
    }
    Scene scene;
    scene.Add(asset.scene_);
    scene.SetMsaaSamples(4);
    scene.mirrored_msaa_ = true;
    scene.environment_ = Environment::LoadHdr(
        examples / "textures/equirectangular/royal_esplanade_2k.hdr.jpg",
        Environment::Resolution::MIPMAPPED_SKY,
        Environment::HdrDecoding::THREE_JS_R187);
    scene.background_environment_ = scene.environment_;
    PerspectiveCamera camera{45, 0.25f, 20};
    const SceneView   view{scene, camera};
    return run(view, [&](unsigned frame) {
        // Apply the same horizontal drag to the initial OrbitControls position.
        const auto angle = (frame - 1) * 0.0025;
        camera.position_.Set(
            static_cast<float>(-0.90 * std::cos(angle) - 0.89 * std::sin(angle)), 0.41f,
            static_cast<float>(-0.89 * std::cos(angle) + 0.90 * std::sin(angle)));
        camera.LookAt(0, 0.25f, 0);
    });
}

}  // namespace

/**
 * @brief Render the selected stock environment and instanced glTF poses.
 * @param renderer Device used to read back the selected frames.
 * @param examples Official asset root.
 * @return RGB comparison sheet in frame order.
 */
Image CaptureOfficialGltfInstancing(Isolated& renderer, const std::filesystem::path& examples) {
    return WithHelmets(examples, [&](const SceneView& view, const auto& pose) {
        return CaptureOfficialFrames(renderer, view, pose, kOfficialCaptureFrames, kOutput, true);
    });
}

/**
 * @brief Time the matching frames without screenshot readback.
 * @param options Native graphics device configuration.
 * @param examples Official asset root.
 */
void BenchmarkOfficialGltfInstancing(
    const IsolatedOptions& options, const std::filesystem::path& examples) {
    WithHelmets(examples, [&](const SceneView& view, const auto& pose) {
        BenchmarkOfficialFrames(options, view, pose, kOutput, {}, true);
    });
}

}  // namespace XOS::Nerion::test
