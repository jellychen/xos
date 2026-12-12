/**
 * @file official-gltf-lamp.cc
 * @brief Import and render the stock glTF physical lamp models with their original HDRI.
 */

#include "official-gltf-lamp.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Check that the imported scene exercises the named glTF extension.
 * @param node Root of the imported subtree.
 * @param lamp Fixture whose extension must be present.
 * @return True when a descendant has the expected nonzero PBR lobe.
 */
[[nodiscard]] bool HasPhysicalLobe(const Object3D& node, OfficialGltfLamp lamp) {
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node)) {
        if (const auto* material = mesh->GetMaterial().Standard()) {
            if (lamp == OfficialGltfLamp::ANISOTROPY ? material->anisotropy_ > 0
                                                     : material->iridescence_ > 0) {
                return true;
            }
        }
    }
    // glTF stores the lamp primitives below transform nodes whose children own the materials.
    return std::ranges::any_of(
        node.Children(), [lamp](const auto& child) { return HasPhysicalLobe(*child, lamp); });
}

/**
 * @brief Own one loaded model and provide the deterministic view for both verification paths.
 */
class LampScene final {
public:

    /**
     * @brief Import the original asset and reproduce the page's HDR and camera settings.
     * @param lamp Original glTF lamp and matching panorama.
     * @param examples Directory containing the original Three.js models and textures.
     * @throws std::runtime_error If the asset is missing the named PBR lobe.
     */
    LampScene(OfficialGltfLamp lamp, const std::filesystem::path& examples)
        : anisotropy_(lamp == OfficialGltfLamp::ANISOTROPY),
          camera_(
              anisotropy_ ? 40.0f : 50.0f,
              anisotropy_ ? 0.01f : 0.05f,
              anisotropy_ ? 10.0f : 20.0f) {
        const auto model = ModelLoader{}.Load(
            examples / "models/gltf" /
            (anisotropy_ ? "AnisotropyBarnLamp.glb" : "IridescenceLamp.glb"));
        if (!model.scene_ || !HasPhysicalLobe(*model.scene_, lamp)) {
            throw std::runtime_error("The stock glTF lamp is missing its physical material");
        }
        scene_.Add(model.scene_);
        scene_.SetMsaaSamples(4);
        scene_.mirrored_msaa_ = true;
        scene_.environment_ = Environment::LoadHdr(
            examples / "textures/equirectangular" /
                (anisotropy_ ? "royal_esplanade_2k.hdr.jpg" : "venice_sunset_1k.hdr"),
            anisotropy_ ? Environment::Resolution::AUTO : Environment::Resolution::DETAILED_SKY,
            Environment::HdrDecoding::THREE_JS_R187);
        scene_.background_environment_ = scene_.environment_;
        scene_.background_blurriness_  = anisotropy_ ? 0.5f : 0.0f;
    }

    /**
     * @brief Move the camera around the original OrbitControls target.
     * @param frame One-based input tick used by the reference page.
     */
    void SetPose(unsigned frame) {
        // Anisotropy uses a prescribed drag from its original eye. Iridescence advances the
        // original automatic orbit, including the initial controls.update() before rendering.
        const auto tick = static_cast<float>(frame);
        const auto azimuth =
            anisotropy_ ? (tick - 1.0f) * 0.0025f : tick * std::numbers::pi_v<float> / 3600.0f;
        const auto x   = anisotropy_ ? -0.35f : 0.35f;
        const auto y   = anisotropy_ ? -0.2f : 0.05f;
        const auto aim = anisotropy_ ? Vec3{0, -0.08f, 0.11f} : Vec3{0, 0.2f, 0};
        const auto z   = 0.35f - aim.z_;
        camera_.position_.Set(
            x * std::cos(azimuth) + z * std::sin(azimuth),
            y,
            aim.z_ + z * std::cos(azimuth) - x * std::sin(azimuth));
        camera_.LookAt(aim.x_, aim.y_, aim.z_);
    }

    /**
     * @brief Borrow the scene and camera for the frame loop.
     * @return View that must not outlive this fixture.
     */
    [[nodiscard]] SceneView View() const {
        return {scene_, camera_};
    }

    /**
     * @brief Read the page's ACES exposure and display encoding.
     * @return Transform applied to the final scene color.
     */
    [[nodiscard]] OutputTransform Output() const noexcept {
        // The reference diagnostic can move the color transform after the linear resolve on
        // both sides. The default capture follows the original WebGL canvas.
        const auto* linearResolve = std::getenv("NXR_REFERENCE_LINEAR_RESOLVE");
        auto output = OutputTransform::DisplaySrgb(ToneMapping::ACES_FILMIC, anisotropy_ ? 1.35f : 1.0f);
        if (linearResolve && std::string_view{linearResolve} == "1") {
            output.srgb_before_resolve_ = false;
        }
        return output;
    }

private:

    /**
     * @brief Whether the model uses the barn lamp's camera and HDR settings.
     */
    bool anisotropy_;

    /**
     * @brief Imported model and its HDR environment.
     */
    Scene scene_;

    /**
     * @brief Camera with the original vertical field of view and clip planes.
     */
    PerspectiveCamera camera_;
};

}  // namespace

/**
 * @brief Capture the lamp under the original HDR and three prescribed camera angles.
 * @param renderer Native renderer used for the comparison image.
 * @param lamp Original glTF lamp to capture.
 * @param examples Path to the Three.js r187 examples directory.
 * @return Top-down image of the selected camera frames.
 */
Image CaptureOfficialGltfLamp(
    Isolated&                    renderer,
    OfficialGltfLamp             lamp,
    const std::filesystem::path& examples) {
    LampScene fixture{lamp, examples};
    return CaptureOfficialFrames(
        renderer,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        kOfficialCaptureFrames,
        fixture.Output(),
        true);
}

/**
 * @brief Measure the visible lamp with identical orbit inputs and no image readback.
 * @param options Native backend configuration.
 * @param lamp Original glTF lamp to measure.
 * @param examples Path to the Three.js r187 examples directory.
 */
void BenchmarkOfficialGltfLamp(
    const IsolatedOptions&       options,
    OfficialGltfLamp             lamp,
    const std::filesystem::path& examples) {
    LampScene fixture{lamp, examples};
    BenchmarkOfficialFrames(
        options,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        fixture.Output(),
        {},
        true);
}

}  // namespace XOS::Nerion::test
