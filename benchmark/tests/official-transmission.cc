/**
 * @file official-transmission.cc
 * @brief Match the stock glass sphere and animated glTF dish under their original panorama.
 */

#include "official-transmission.h"
#include "official-frame-sequence.h"

#include "../../components/nerion/animation/mixer.h"
#include "../../components/nerion/asset/model/loader.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Reproduce the original canvas stripe as a linear, independently tiled opacity map.
 * @return Shared texture in the sphere's top-down UV convention.
 */
std::shared_ptr<const Texture> MakeOpacityStripes() {
    // The upper canvas row is transparent black, while the lower row is opaque white.
    Image image{
        {2, 2},
        {0, 0, 0, 0, 0, 0, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255}
    };
    constexpr TextureSampling sampling{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .mipmap_        = TextureSampling::Mipmap::LINEAR,
        .wrap_u_        = TextureSampling::Wrap::REPEAT,
        .wrap_v_        = TextureSampling::Wrap::REPEAT};
    return Texture::WithCoordinates(
        std::make_shared<const Texture>(std::move(image), TextureColorSpace::LINEAR, sampling),
        {
            .offset_ = {0, -0.5f},
              .scale_ = {1,  3.5f}
    });
}

/**
 * @brief Set the untouched stock camera and attach the sky and double-sided physical sphere.
 * @param scene Scene that retains the mesh and shared environment.
 * @param camera Perspective camera with the reference's field of view and depth range.
 * @param panorama Stock Ultra HDR image, reused for illumination and camera background.
 * @return Borrowed physical parameters owned by the scene mesh.
 */
MeshStandardParameters& ConfigureTransmission(
    Scene&                       scene,
    PerspectiveCamera&           camera,
    const std::filesystem::path& panorama) {
    scene.SetMsaaSamples(4);
    scene.mirrored_msaa_   = true;
    scene.environment_ = Environment::LoadHdr(panorama, Environment::Resolution::DETAILED_SKY);
    scene.background_environment_ = scene.environment_;
    camera.position_.z_           = 120;

    MeshStandardMaterial glass;
    glass.transparent_  = true;
    glass.side_         = MaterialSide::DOUBLE;
    glass.transmission_ = 1;
    glass.ior_          = 1.5f;
    glass.alpha_map_    = MakeOpacityStripes();
    return *scene.CreateChild<Mesh>(Geometry::Sphere(20, 64, 32), glass)->GetMaterial().Standard();
}

/**
 * @brief Check that a sky binding can fall back without touching the material lighting atlas.
 * @param scene Fixture scene temporarily switched to a prefiltered background.
 * @param view Reference scene with the stock 2048 by 1024 panorama.
 */
void VerifySkyBindings(Scene& scene, const SceneView& view) {
    const auto& lighting = view.GetScene().environment_->Atlas();
    const auto  skyFor   = [&](int textureLimit) {
        Detail::Compositor compositor{textureLimit};
        const auto&        frame = compositor.Build(view, kOfficialCaptureSize, 1, {0, 0, 0, 1});
        const auto sky = std::ranges::find_if(frame.draws_, &Detail::Draw::environment_background_);
        const auto pass = std::ranges::find_if(frame.passes_, [](const auto& operation) {
            const auto* draw = std::get_if<Detail::DrawPass>(&operation);
            return draw && draw->environment_;
        });
        if (sky == frame.draws_.end() || pass == frame.passes_.end() ||
            std::get<Detail::DrawPass>(*pass).environment_ != lighting) {
            throw std::runtime_error(
                "Choosing a sky changed the official scene's lighting bindings");
        }
        auto texture = sky->Material().EnvironmentAtlas();
        compositor.Finish(false);
        return texture;
    };

    // A device limited to GLES 3.0's minimum uses the shared lighting atlas. The sharp
    // background is one padded band on a device that can sample the full texture.
    const auto fallback          = skyFor(2048);
    const auto detailed          = skyFor(4096);
    scene.background_blurriness_ = 0.5f;
    const auto blurred           = skyFor(4096);
    scene.background_blurriness_ = 0.0f;
    if (fallback != lighting || blurred != lighting || !detailed || detailed == lighting ||
        !detailed->IsRgba16f() || detailed->GetImage().size_ != PixelSize{3078, 2052}) {
        throw std::runtime_error("The official HDR sky did not honor the sampled texture limit");
    }
}

/**
 * @brief Set two stock GUI controls reproducibly while keeping the first frame at defaults.
 * @param glass Borrowed physical settings for the current render.
 * @param frame One-based tick shared with the original browser example.
 */
void SetOptics(MeshStandardParameters& glass, unsigned frame) {
    const auto tick  = static_cast<float>(frame - 1);
    glass.roughness_ = tick * 0.005f;
    glass.thickness_ = tick * 0.02f;
}

/**
 * @brief Original ACES display exposure and transfer.
 */
constexpr OutputTransform kOutput{.tone_mapping_ = ToneMapping::ACES_FILMIC, .srgb_ = true};

/**
 * @brief Locate a primitive that exercises transmission through a bounded volume.
 * @param node Imported hierarchy or mesh to inspect.
 * @return True when a descendant has the dish's nonzero transmission and thickness.
 */
[[nodiscard]] bool HasDishMaterial(const Object3D& node) {
    if (const auto* mesh = dynamic_cast<const Mesh*>(&node)) {
        const auto* material = mesh->GetMaterial().Standard();
        if (material && material->transmission_ > 0 && material->thickness_ > 0) {
            return true;
        }
    }

    // A glTF node can hold several primitive meshes below its transform node.
    return std::ranges::any_of(
        node.Children(), [](const auto& child) { return HasDishMaterial(*child); });
}

/**
 * @brief Own the animated glTF dish, shared HDR environment and stock perspective camera.
 */
class DishScene final {
public:

    /**
     * @brief Load the untouched Draco model and reproduce its lighting and camera settings.
     * @param examples Directory containing the stock model and Royal Esplanade panorama.
     * @throws std::runtime_error If the material or animation required by the example is missing.
     */
    explicit DishScene(const std::filesystem::path& examples) {
        const auto asset =
            ModelLoader{}.Load(examples / "models/gltf/IridescentDishWithOlives.glb");
        if (!asset.scene_ || !HasDishMaterial(*asset.scene_) || asset.animations_.empty() ||
            asset.animations_.front()->tracks_.empty()) {
            throw std::runtime_error("The official glTF dish is missing its material or animation");
        }

        scene_.Add(asset.scene_);
        mixer_.ClipAction(asset.animations_.front()).Play();
        scene_.SetMsaaSamples(4);
        scene_.mirrored_msaa_  = true;
        scene_.environment_ = Environment::LoadHdr(
            examples / "textures/equirectangular/royal_esplanade_2k.hdr.jpg",
            Environment::Resolution::AUTO,
            Environment::HdrDecoding::THREE_JS_R187);
        scene_.background_environment_ = scene_.environment_;
        scene_.background_blurriness_  = 0.35f;
    }

    /**
     * @brief Sample the model clip and the automatic orbit at a prescribed tick.
     * @param frame One-based 60 Hz reference tick, with frame one at the authored eye.
     */
    void SetPose(unsigned frame) {
        // Use the page's rotation speed of 0.75 turns per minute across independent runs.
        const auto tick    = static_cast<double>(frame - 1);
        const auto azimuth = tick * std::numbers::pi / 2400.0;
        mixer_.SetTime(tick / 60.0);
        camera_.position_.Set(
            static_cast<float>(0.7 * std::sin(azimuth)),
            0.4f,
            static_cast<float>(0.7 * std::cos(azimuth)));
        camera_.LookAt(0, 0.1f, 0);
    }

    /**
     * @brief Borrow the camera and scene for the two frame-sequence entry points.
     * @return View valid for the lifetime of this fixture.
     */
    [[nodiscard]] SceneView View() const {
        return {scene_, camera_};
    }

private:

    /**
     * @brief Imported dish, its animated children and the shared panorama.
     */
    Scene scene_;

    /**
     * @brief Stock field of view and near/far planes.
     */
    PerspectiveCamera camera_{45, 0.25f, 20};

    /**
     * @brief Owns the action that targets the original animated nodes.
     */
    AnimationMixer mixer_;
};

/**
 * @brief Stock glTF page settings, applying ACES and sRGB before the canvas resolve.
 */
constexpr auto kDishOutput = OutputTransform::DisplaySrgb(ToneMapping::ACES_FILMIC, 1.0f);

}  // namespace

/**
 * @brief Capture the official glass sphere at the shared input ticks.
 * @param renderer Device used to read back each camera frame.
 * @param panorama Stock Ultra HDR image.
 * @return Vertical RGB comparison sheet.
 */
Image CaptureOfficialTransmission(Isolated& renderer, const std::filesystem::path& panorama) {
    PerspectiveCamera camera{40, 1, 2000};
    Scene             scene;
    auto&             glass = ConfigureTransmission(scene, camera, panorama);
    const SceneView   view{scene, camera};
    VerifySkyBindings(scene, view);
    return CaptureOfficialFrames(
        renderer,
        view,
        [&](unsigned frame) { SetOptics(glass, frame); },
        kOfficialCaptureFrames,
        kOutput);
}

/**
 * @brief Measure update-to-GPU-completion latency for the official glass sphere.
 * @param options Backend and native driver settings.
 * @param panorama Stock Ultra HDR image prepared outside the timed interval.
 */
void BenchmarkOfficialTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& panorama) {
    PerspectiveCamera camera{40, 1, 2000};
    Scene             scene;
    auto&             glass = ConfigureTransmission(scene, camera, panorama);
    const SceneView   view{scene, camera};
    BenchmarkOfficialFrames(
        options, view, [&](unsigned frame) { SetOptics(glass, frame); }, kOutput);
}

/**
 * @brief Capture three poses of the original animated transmission model.
 * @param renderer Native device used for render and readback.
 * @param examples Directory containing the stock Three.js model and panorama.
 * @return Top-down comparison sheet in browser capture order.
 */
Image CaptureOfficialGltfTransmission(Isolated& renderer, const std::filesystem::path& examples) {
    DishScene fixture{examples};
    return CaptureOfficialFrames(
        renderer,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        kOfficialCaptureFrames,
        kDishOutput,
        true);
}

/**
 * @brief Time the same animation and camera inputs without screenshot readback.
 * @param options Native rendering backend and driver configuration.
 * @param examples Directory containing the stock Three.js model and panorama.
 */
void BenchmarkOfficialGltfTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& examples) {
    DishScene fixture{examples};
    BenchmarkOfficialFrames(
        options,
        fixture.View(),
        [&](unsigned frame) { fixture.SetPose(frame); },
        kDishOutput,
        {},
        true);
}

/**
 * @brief Timestamp the separate opaque backdrop and display raster of the animated dish.
 * @param options Native Vulkan backend and driver configuration.
 * @param examples Directory containing the stock Three.js model and panorama.
 */
void ProfileOfficialGltfTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& examples) {
    DishScene fixture{examples};
    ProfileOfficialGlassFrames(
        options, fixture.View(), [&](unsigned frame) { fixture.SetPose(frame); }, kDishOutput);
}

/**
 * @brief Timestamp both glass captures and isolate the cost of the backface raster footprint.
 * @param options Native Vulkan backend and driver configuration.
 * @param panorama Stock Ultra HDR image prepared outside the timed intervals.
 * @throws std::invalid_argument If the requested backend is not Vulkan.
 */
void ProfileOfficialTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& panorama) {
    if (options.backend_ != Backend::VULKAN) {
        throw std::invalid_argument("Official transmission stage profiling requires Vulkan");
    }
    using Detail::ReadbackProfile;

    PerspectiveCamera camera{40, 1, 2000};
    Scene             scene;
    auto&             glass = ConfigureTransmission(scene, camera, panorama);
    const SceneView   view{scene, camera};

    auto timedOptions               = options;
    timedOptions.enable_gpu_timing_ = true;
    const auto         device       = Detail::MakeDevice(timedOptions);
    Detail::Compositor compositor{device->MaxSampledTextureExtent()};

    // Touch both glass pipelines and upload the textures before querying individual phases.
    constexpr unsigned kWarmup  = 7;
    constexpr unsigned kSamples = 40;
    const auto         render   = [&](unsigned frame, ReadbackProfile* profile) {
        SetOptics(glass, frame);
        const auto& plan = compositor.Build(view, kOfficialCaptureSize, 1, {0, 0, 0, 1}, kOutput);
        static_cast<void>(device->Readback(plan, profile));
        compositor.Finish(true);
    };
    for (unsigned i = 1; i <= kWarmup; ++i) {
        render(i, nullptr);
    }

    constexpr std::array kModes{
        "Backface capture", "Beauty pass", "Backface with a one-pixel scissor"};
    constexpr std::array kStages{
        std::pair{        "GPU render",        &ReadbackProfile::gpu_render_ms_},
        std::pair{     "Backdrop copy", &ReadbackProfile::transmission_copy_ms_},
        std::pair{"Backdrop mip chain", &ReadbackProfile::transmission_mips_ms_},
        std::pair{        "Draw range", &ReadbackProfile::transmission_draw_ms_},
        std::pair{ "Output conversion",            &ReadbackProfile::output_ms_}
    };
    for (std::size_t mode = 0; mode < kModes.size(); ++mode) {
        std::cout << kModes[mode] << '\n';
        std::array<std::vector<double>, kStages.size()> samples;
        for (unsigned i = 1; i <= kSamples; ++i) {
            // A one-pixel scissor keeps the same geometry, resolves and attachment loads.
            // Only the first capture uses it so the main scene never times an empty sky.
            ReadbackProfile profile{
                .measure_scene_output_         = true,
                .measure_transmission_capture_ = true,
                .transmission_capture_index_   = mode == 1 ? 1u : 0u,
                .transmission_single_pixel_    = mode == 2};
            render(i, &profile);
            for (std::size_t stage = 0; stage < kStages.size(); ++stage) {
                // A missing driver timestamp contributes no sample to the median.
                if (const auto elapsed = profile.*kStages[stage].second) {
                    samples[stage].push_back(*elapsed);
                }
            }
        }
        for (std::size_t stage = 0; stage < kStages.size(); ++stage) {
            auto& times = samples[stage];
            std::cout << "  " << kStages[stage].first << ' ';
            if (!times.empty()) {
                std::ranges::sort(times);
                std::cout << "p50 " << times[(times.size() - 1) / 2] << " ms ";
            }
            std::cout << '(' << times.size() << '/' << kSamples << " timestamps)\n";
        }
    }
}

}  // namespace XOS::Nerion::test
