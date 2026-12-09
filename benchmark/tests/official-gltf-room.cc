/**
 * @file official-gltf-room.cc
 * @brief Native comparison fixtures for original dispersion and sheen glTF pages.
 */

#include "official-gltf-room.h"
#include "official-frame-sequence.h"
#include "official-room.h"

#include "../../components/nerion/adapter/readback-profile.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/camera/cube.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Validate that the selected asset exercises the physical material under test.
 * @param node Imported scene node whose descendants may hold a material.
 * @param sample Original fixture that determines the expected material.
 * @return True when a descendant has a nonzero contribution from the named lobe.
 */
[[nodiscard]] bool HasLobe(const Object3D& node, OfficialGltfRoom sample) {
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node)) {
        if (const auto* material = mesh->GetMaterial().Standard()) {
            const auto& sheen = material->sheen_color_;
            if (sample == OfficialGltfRoom::DISPERSION
                    ? material->transmission_ > 0 && material->dispersion_ > 0
                    : std::max({sheen.r_, sheen.g_, sheen.b_}) > 0) {
                return true;
            }
        }
    }
    // The loader keeps glTF transforms above the mesh holding the material.
    return std::ranges::any_of(
        node.Children(), [sample](const auto& child) { return HasLobe(*child, sample); });
}

/**
 * @brief Own the original glTF, room probe and deterministic camera for both harness paths.
 */
class RoomAssetScene final {
public:

    /**
     * @brief Load the authored model and build the room to be captured on the consuming device.
     * @param sample Which original r187 page to reproduce.
     * @param examples Directory containing the original GLB assets.
     * @throws std::runtime_error If the imported asset is missing its expected material lobe.
     */
    RoomAssetScene(OfficialGltfRoom sample, const std::filesystem::path& examples)
        : dispersion_(sample == OfficialGltfRoom::DISPERSION),
          camera_(45.0f, dispersion_ ? 0.01f : 0.1f, dispersion_ ? 5.0f : 20.0f) {
        const auto model = ModelLoader{}.Load(
            examples / "models/gltf" / (dispersion_ ? "DispersionTest.glb" : "SheenChair.glb"));
        if (!model.scene_ || !HasLobe(*model.scene_, sample)) {
            throw std::runtime_error("The stock room example is missing its physical material");
        }
        ConfigureOfficialRoom(room_);
        scene_.Add(model.scene_);
        scene_.SetMsaaSamples(4);
        scene_.webgl_msaa_  = true;
        scene_.environment_ = target_->GetEnvironment();
        if (dispersion_) {
            // The glass grid uses the same room for reflection and the blurred backdrop.
            scene_.background_environment_ = scene_.environment_;
            scene_.background_blurriness_  = 0.5f;
        } else {
            // Exact linear equivalent of the page's #bbbbbb WebGL clear.
            constexpr float kGray = 0.496933f;
            scene_.background_    = Color{kGray, kGray, kGray, 1};
        }
    }

    /**
     * @brief Update the stock camera from its initial eye to one prescribed orbit angle.
     * @param frame One-based input tick measured at a fixed angular step.
     */
    void SetPose(unsigned frame) {
        const double angle = static_cast<double>(frame - 1) * 0.0025;
        const double x     = dispersion_ ? 0.1 : -0.75;
        const double z     = dispersion_ ? 0.15 : 1.25;
        camera_.position_.Set(
            static_cast<float>(x * std::cos(angle) + z * std::sin(angle)),
            dispersion_ ? 0.05f : 0.7f,
            static_cast<float>(z * std::cos(angle) - x * std::sin(angle)));
        camera_.LookAt(0, dispersion_ ? 0.0f : 0.35f, 0);
    }

    /**
     * @brief Borrow the displayed scene and its updated camera.
     * @return View valid for the lifetime of this fixture.
     */
    [[nodiscard]] SceneView View() const {
        return {scene_, camera_};
    }

    /**
     * @brief Get the display curve and exposure configured by the original page.
     * @return WebGL canvas output transform.
     */
    [[nodiscard]] OutputTransform Output() const noexcept {
        return OutputTransform::WebGl(
            dispersion_ ? ToneMapping::NEUTRAL : ToneMapping::ACES_FILMIC);
    }

    /**
     * @brief Publish the room probe through the public capture path before taking screenshots.
     * @param renderer Device that will use the captured environment.
     */
    void Prepare(Isolated& renderer) const {
        probe_.Update(renderer, room_);
    }

    /**
     * @brief Publish the same room probe outside a profiled device's frame interval.
     * @param device Device that will use the captured environment.
     * @param compositor Recorder responsible for that device's retained targets.
     */
    void Prepare(Detail::Device& device, Detail::Compositor& compositor) const {
        device.Update(compositor.BuildCube(probe_, room_, {0, 0, 0, 1}));
        compositor.Finish(true);
    }

private:

    /**
     * @brief Select the authored glass camera, background and output curve.
     */
    bool dispersion_;

    /**
     * @brief Punctual light, room walls and radiance panels seen by the HDR cube camera.
     */
    Scene room_;

    /**
     * @brief Imported model and its captured environment.
     */
    Scene scene_;

    /**
     * @brief 256-pixel faces used for prefiltering and reflection.
     */
    std::shared_ptr<CubeRenderTarget> target_ = std::make_shared<CubeRenderTarget>(256, true);

    /**
     * @brief Camera with the room's world origin and far distance.
     */
    CubeCamera probe_{0.1f, 100.0f, target_};

    /**
     * @brief Stock 45-degree display camera with the sample's clip planes.
     */
    PerspectiveCamera camera_;
};

}  // namespace

/**
 * @brief Capture three fixed orbit poses using the original model and lighting.
 * @param renderer Device used to build the room probe and render the model.
 * @param sample Original r187 example to capture.
 * @param examples Directory containing the Three.js r187 examples assets.
 * @return Vertically stacked image at the browser canvas dimensions.
 */
Image CaptureOfficialGltfRoom(
    Isolated&                    renderer,
    OfficialGltfRoom             sample,
    const std::filesystem::path& examples) {
    RoomAssetScene fixture{sample, examples};
    fixture.Prepare(renderer);
    return CaptureOfficialFrames(
        renderer,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        kOfficialCaptureFrames,
        fixture.Output(),
        true);
}

/**
 * @brief Time the same orbit through GPU completion, excluding room setup and readback.
 * @param options Native device selection and configuration.
 * @param sample Original r187 example to measure.
 * @param examples Directory containing the Three.js r187 examples assets.
 */
void BenchmarkOfficialGltfRoom(
    const IsolatedOptions&       options,
    OfficialGltfRoom             sample,
    const std::filesystem::path& examples) {
    RoomAssetScene fixture{sample, examples};
    BenchmarkOfficialFrames(
        options,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        fixture.Output(),
        [&](Detail::Device& device, Detail::Compositor& compositor) {
            fixture.Prepare(device, compositor);
        },
        true);
}

/**
 * @brief Timestamp the opaque capture, backdrop preparation and display raster on Vulkan.
 * @param options Native backend and driver configuration.
 * @param examples Directory containing the Three.js r187 examples assets.
 * @throws std::invalid_argument If the selected backend does not expose this profiling mode.
 */
void ProfileOfficialGltfDispersion(
    const IsolatedOptions&       options,
    const std::filesystem::path& examples) {
    using Detail::ReadbackProfile;
    if (options.backend_ != Backend::VULKAN) {
        throw std::invalid_argument("Official dispersion stage profiling requires Vulkan");
    }
    RoomAssetScene fixture{OfficialGltfRoom::DISPERSION, examples};
    auto           timedOptions     = options;
    timedOptions.enable_gpu_timing_ = true;
    const auto         device       = Detail::MakeDevice(timedOptions);
    Detail::Compositor compositor{device->MaxSampledTextureExtent()};
    fixture.Prepare(*device, compositor);
    const auto view = fixture.View();
    // The profile uses the same standalone plan as the full-frame benchmark. Transfer to
    // the CPU only happens after its GPU timestamps have closed.
    const auto render = [&](unsigned frame, ReadbackProfile* profile) {
        fixture.SetPose(frame);
        const auto& plan = compositor.Build(
            view,
            kOfficialCaptureSize,
            1,
            {0, 0, 0, 1},
            fixture.Output(),
            true,
            {},
            false,
            false,
            true);
        static_cast<void>(device->Readback(plan, profile));
        compositor.Finish(true);
    };
    constexpr unsigned kWarm    = 7;
    constexpr unsigned kSamples = 40;
    for (unsigned frame = 1; frame <= kWarm; ++frame) {
        render(frame, nullptr);
    }
    constexpr std::array kStages{
        std::pair{            "GPU render",        &ReadbackProfile::gpu_render_ms_},
        std::pair{"Opaque backdrop raster",        &ReadbackProfile::scene_draw_ms_},
        std::pair{         "Backdrop copy", &ReadbackProfile::transmission_copy_ms_},
        std::pair{    "Backdrop mip chain", &ReadbackProfile::transmission_mips_ms_},
        std::pair{        "Display raster", &ReadbackProfile::transmission_draw_ms_},
    };
    std::array<std::vector<double>, kStages.size()> samples;
    for (unsigned frame = 1; frame <= kSamples; ++frame) {
        ReadbackProfile profile{
            .measure_scene_output_ = true, .measure_transmission_capture_ = true};
        render(frame, &profile);
        for (std::size_t index = 0; index < kStages.size(); ++index) {
            // A missing driver timestamp must not be counted as a zero-duration stage.
            if (const auto ms = profile.*kStages[index].second) {
                samples[index].push_back(*ms);
            }
        }
    }
    for (std::size_t index = 0; index < kStages.size(); ++index) {
        auto& times = samples[index];
        if (times.size() != kSamples) {
            throw std::runtime_error("The original dispersion plan did not report every stage");
        }
        std::ranges::sort(times);
        std::cout << kStages[index].first << " p50 " << times[kSamples / 2 - 1] << " ms, p95 "
                  << times[kSamples * 95 / 100 - 1] << " ms\n";
    }
}

}  // namespace XOS::Nerion::test
