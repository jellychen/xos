/**
 * @file environment-rotation.cc
 * @brief Capture the direction-coded panorama used by environment-rotation.mjs.
 * @details Run nerion_environment_tests BACKEND OUTPUT [ANGLE_DIRECTORY] [--hdr=FILE] [--oidn]
 * after generating the pose file. Each pose changes an existing Scene without replacing its
 * materials or atlas.
 */

#include "official-frame-sequence.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/ibl/environment.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/tracer/trace-backend.h"
#include "../../components/nerion/utils/write-png.h"

#ifdef NXR_ENVIRONMENT_TRACING
#include "../../components/nerion/tracer/trace-display.h"
#include "../../components/nerion/tracer/tracer.h"
#include <future>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Nerion::test {

/**
 * @brief Encode world XYZ in linear RGB so a wrong sign changes the observed color.
 * @return A single panorama shared by all poses and both lighting and background.
 */
std::shared_ptr<const Environment> DirectionMap() {
    constexpr PixelSize kSize{512, 256};
    constexpr float     kPi = std::numbers::pi_v<float>;
    std::vector<float>  pixels;
    pixels.reserve(kSize.width_ * kSize.height_ * 3);
    /*
     * Nerion receives top-down rows. The browser fixture flips the same rows
     * at upload so that the north pole is positive Y for both renderers.
     */
    for (int y = 0; y < kSize.height_; ++y) {
        const float theta = kPi * (y + 0.5f) / kSize.height_;
        for (int x = 0; x < kSize.width_; ++x) {
            const float phi = 2 * kPi * ((x + 0.5f) / kSize.width_ - 0.5f);
            pixels.push_back(0.5f + 0.42f * std::sin(theta) * std::cos(phi));
            pixels.push_back(0.5f + 0.42f * std::cos(theta));
            pixels.push_back(0.5f + 0.42f * std::sin(theta) * std::sin(phi));
        }
    }
    return Environment::FromEquirectangular(kSize, pixels);
}

/**
 * @brief Cover the diffuse lobes and the independent reflectance and coating lobes.
 * @param scene Destination for two rows of flat and curved receivers.
 */
void AddReceivers(Scene& scene) {
    MeshStandardMaterial mirror;
    mirror.metalness_          = 1;
    mirror.roughness_          = 0.05f;
    MeshStandardMaterial satin = mirror;
    satin.roughness_           = 0.53f;
    MeshStandardMaterial coated;
    coated.roughness_           = 0.64f;
    coated.clearcoat_           = 1;
    coated.clearcoat_roughness_ = 0.15f;

    /*
     * Flat surfaces isolate the direction at the center of each sample.
     * Curved surfaces expose discontinuities between prefiltered cube faces.
     */
    const auto plane  = Geometry::Plane(1.26f, 1.26f);
    const auto sphere = Geometry::Sphere(0.65f, 64, 32);
    const auto add    = [&](float x, const auto& material) {
        for (const bool flat : {true, false}) {
            auto mesh = std::make_shared<Mesh>(flat ? plane : sphere, material);
            mesh->position_.Set(x, flat ? 0.83f : -0.83f, 0);
            scene.Add(mesh);
        }
    };
    add(-2.4f, MeshLambertMaterial{});
    add(-0.8f, mirror);
    add(0.8f, satin);
    add(2.4f, coated);
}

/**
 * @brief Exercise the public API with the input representation supplied to the browser.
 * @param values Euler angles, axis direction or quaternion vector part.
 * @param mode Axis order or the requested conversion.
 * @param w Axis angle in radians or quaternion scalar part.
 * @return Native rotation independent of the browser's computed orientation.
 * @throws std::invalid_argument If the pose requests an unknown order or invalid rotation.
 */
PanoramaRotation Orientation(const Vec3& values, std::string_view mode, float w) {
    /*
     * Test conversions in non-default orders to expose any loss of order during assignment.
     */
    PanoramaRotation rotation{values};
    if (mode == "axis") {
        rotation.order_ = EulerOrder::YXZ;
        return rotation.SetFromAxisAngle(values, w);
    }
    if (mode == "quat") {
        rotation.order_ = EulerOrder::ZXY;
        return rotation.SetFromQuaternion({values.x_, values.y_, values.z_, w});
    }
    if (mode == "reorder") {
        return rotation.Reorder(EulerOrder::YZX);
    }

    /*
     * Numeric angle fields always stay in XYZ order. Only composition order changes.
     */
    constexpr std::array orders{"XYZ", "XZY", "YXZ", "YZX", "ZXY", "ZYX"};
    const auto           it = std::find(orders.begin(), orders.end(), mode);
    if (it == orders.end()) {
        throw std::invalid_argument("Unknown orientation " + std::string{mode});
    }
    return rotation.Set(
        values.x_, values.y_, values.z_, static_cast<EulerOrder>(it - orders.begin()));
}

#ifdef NXR_ENVIRONMENT_TRACING
/**
 * @brief Capture a path-traced frame using the same display transform as the reference.
 * @param scene Scene holding the independently oriented light and sky.
 * @param camera Unchanged reference camera.
 * @param backend Explicit integrator to verify.
 * @param denoise Produce a separate high-sample OIDN preview for inspection.
 * @return Opaque RGBA8 image encoded from linear radiance without filmic tone mapping.
 * @throws std::runtime_error If the integrator fails or changes the requested device.
 */
Image TracePose(const Scene& scene, const Camera& camera, TraceBackend backend, bool denoise) {
    /*
     * Keep a fixed seed and sample count for quantitative captures. Denoising can mix sky and
     * object pixels, so it is available only in the separate higher-sample preview.
     */
    const TraceOptions options{
        .size_                    = kOfficialCaptureSize,
        .samples_per_pixel_       = denoise ? 96u : 16u,
        .max_bounces_             = 2,
        .denoise_                 = denoise,
        .backend_                 = backend,
        .require_gpu_integration_ = backend != TraceBackend::CPU};
    /*
     * Keep the delivery slot alive until the worker exits, including after a timeout.
     * A stalled queue must fail the capture rather than block subsequent backend checks.
     */
    const auto promise   = std::make_shared<std::promise<TraceResult>>();
    auto       completed = promise->get_future();
    auto       stop = Tracer::RenderAsync(scene, camera, options, [promise](TraceResult result) {
        promise->set_value(std::move(result));
    });
    if (completed.wait_for(std::chrono::minutes{5}) != std::future_status::ready) {
        stop.request_stop();
        throw std::runtime_error("Timed out waiting for Tracer");
    }
    auto frame = completed.get();
    if (frame.error_code_ != TraceError::NONE || frame.cancelled_ || frame.backend_ != backend ||
        frame.gpu_integration_ != options.require_gpu_integration_ ||
        frame.image_.size_ != options.size_ ||
        frame.linear_pixels_.size() != options.size_.width_ * options.size_.height_ ||
        frame.image_.pixels_.size() != frame.linear_pixels_.size() * 4) {
        throw std::runtime_error("Trace pose failed or changed backend: " + frame.error_);
    }
    if (denoise && (!frame.denoised_ || !frame.denoise_guides_ ||
                    frame.gpu_denoise_ != options.require_gpu_integration_)) {
        throw std::runtime_error("Missing OIDN pass on requested device: " + frame.denoise_error_);
    }

    /*
     * Reuse the display allocation. Keep the original alpha so the verifier catches holes.
     */
    auto* pixel = frame.image_.pixels_.data();
    for (const auto& color : frame.linear_pixels_) {
        if (!std::isfinite(color.r_ + color.g_ + color.b_)) {
            throw std::runtime_error("Nonfinite radiance");
        }
        pixel[0] = Detail::EncodeTraceSrgb(std::clamp(color.r_, 0.0f, 1.0f));
        pixel[1] = Detail::EncodeTraceSrgb(std::clamp(color.g_, 0.0f, 1.0f));
        pixel[2] = Detail::EncodeTraceSrgb(std::clamp(color.b_, 0.0f, 1.0f));
        pixel += 4;
    }
    return std::move(frame.image_);
}
#endif

/**
 * @brief Run lossless captures and a separate raster GPU completion benchmark.
 * @param options Explicit raster hardware selection.
 * @param trace Explicit path integrator, or empty for rasterization.
 * @param root Directory containing poses.txt from the browser fixture.
 * @param hdr Optional RGBE panorama. The default is the analytic direction map.
 * @param denoise Require OIDN when producing a Tracer preview.
 * @throws std::invalid_argument If the input pose file is invalid or missing.
 */
void RunEnvironmentTest(
    const IsolatedOptions&       options,
    std::optional<TraceBackend>  trace,
    const std::filesystem::path& root,
    const std::filesystem::path& hdr,
    [[maybe_unused]] bool        denoise) {
    /*
     * Never create a raster device while testing a standalone path integrator.
     */
    std::optional<Isolated> renderer;
    if (!trace) {
        renderer.emplace(options);

        /*
         * Keep faint HDR radiance in floating point until the final sRGB conversion.
         */
        renderer->SetOutputTransform({.srgb_ = true, .linear_hdr_ = !hdr.empty()});
    }

    /*
     * Both maps share the same immutable panorama throughout the sequence.
     */
    Scene scene;
    if (hdr.empty()) {
        scene.environment_ = DirectionMap();
    } else {
        scene.environment_ = Environment::LoadHdr(
            hdr, Environment::Resolution::MIPMAPPED_SKY, Environment::HdrDecoding::THREE_JS_R187);
    }
    scene.background_environment_      = scene.environment_;
    scene.environment_shadows_enabled_ = false;
    AddReceivers(scene);
    PerspectiveCamera camera{42, 0.1f, 100};
    camera.position_.Set(0, 0, 6);
    camera.LookAt(0, 0, 0);
    const SceneView view{scene, camera};

    /*
     * Read one line at a time so incomplete rows cannot consume the next pose.
     * Old pose files have only the first ten columns and use intrinsic XYZ.
     */
    std::ifstream poses{root / "poses.txt"};
    std::string   line;
    unsigned      count = 0;
    while (std::getline(poses, line)) {
        std::istringstream row{line};
        std::string        name, lightOrder{"XYZ"}, skyOrder{"XYZ"};
        Vec3               light, sky;
        float              lightW{}, skyW{};
        if (!(row >> name >> light.x_ >> light.y_ >> light.z_ >> sky.x_ >> sky.y_ >> sky.z_ >>
              scene.environment_intensity_ >> scene.background_intensity_ >>
              scene.background_blurriness_) ||
            name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-") != std::string::npos) {
            throw std::invalid_argument("Invalid environment pose");
        }
        if (row >> lightOrder) {
            std::string extra;
            if (!(row >> skyOrder >> lightW >> skyW) || row >> extra) {
                throw std::invalid_argument("Invalid rotation inputs");
            }
        }
        scene.environment_rotation_ = Orientation(light, lightOrder, lightW);
        scene.SetBackgroundRotation(Orientation(sky, skyOrder, skyW));

        /*
         * Save the actual result of the requested pipeline without a fallback renderer.
         */
        Image image;
        if (renderer) {
            image = renderer->RenderToImage(view, kOfficialCaptureSize);
        }
#ifdef NXR_ENVIRONMENT_TRACING
        else {
            image = TracePose(scene, camera, *trace, denoise);
        }
#endif
        Detail::WritePng(image, root / (name + ".png"), true);
        ++count;
    }
    if (!count || !poses.eof()) {
        throw std::runtime_error("Missing environment poses");
    }
    if (trace) {
        return;
    }

    /*
     * Time changes without image transfers. The restored pose must also support legacy yaw.
     */
    BenchmarkOfficialFrames(
        options,
        view,
        [&](unsigned frame) {
            const float phase           = 0.03f * frame;
            scene.environment_rotation_ = phase;
            scene.background_rotation_  = -phase;
        },
        renderer->GetOutputTransform(),
        {},
        true);
}

}  // namespace XOS::Nerion::test

/**
 * @brief Require explicit hardware and never report unavailable backends as passing.
 * @param argc Number of command line arguments including the executable.
 * @param argv Backend, output directory, optional ANGLE directory, --hdr=FILE and --oidn.
 * @return Zero after saving all frames, otherwise one.
 */
int main(int argc, char** argv) try {
    using namespace XOS::Nerion;
    if (argc < 3 || argc > 5) {
        throw std::invalid_argument(
            "Expected BACKEND OUTPUT [ANGLE_DIRECTORY] [--hdr=FILE] [--oidn]");
    }

    /*
     * Resolve the requested backend before loading any environment or device resources.
     */
    IsolatedOptions             options;
    std::optional<TraceBackend> trace;
    std::filesystem::path       hdr;
    bool                        denoise{};
    const std::string_view      backend{argv[1]};
    if (backend == "metal") {
        options.backend_ = Backend::METAL;
    } else if (backend == "gles") {
        options.backend_ = Backend::GLES;
    } else if (backend == "vulkan") {
        options.backend_ = Backend::VULKAN;
    } else if (backend == "d3d12") {
        options.backend_ = Backend::D3D12;
#ifdef NXR_ENVIRONMENT_TRACING
    } else if (backend == "trace-cpu") {
        trace = TraceBackend::CPU;
    } else if (backend == "trace-metal-native") {
        trace = TraceBackend::METAL_RAY_TRACING;
    } else if (backend == "trace-metal-compute") {
        trace = TraceBackend::METAL_COMPUTE;
    } else if (backend == "trace-vulkan-compute") {
        trace = TraceBackend::VULKAN_COMPUTE;
    } else if (backend == "trace-vulkan-native") {
        trace = TraceBackend::VULKAN_RAY_TRACING;
    } else if (backend == "trace-cuda") {
        trace = TraceBackend::CUDA;
    } else if (backend == "trace-directx") {
        trace = TraceBackend::DIRECTX_COMPUTE;
#endif
    } else {
        throw std::invalid_argument("Unknown backend");
    }

    /*
     * Do not silently replace a missing HDR argument with the analytic fixture.
     */
    for (int i = 3; i < argc; ++i) {
        const std::string_view arg{argv[i]};
        if (arg.starts_with("--hdr=") && arg.size() > 6 && hdr.empty()) {
            hdr = arg.substr(6);
        } else if (arg == "--oidn" && trace && !denoise) {
            denoise = true;
        } else if (
            backend == "gles" && !arg.starts_with("--") &&
            options.angle_library_directory_.empty()) {
            options.angle_library_directory_ = arg;
        } else {
            throw std::invalid_argument("Invalid environment option");
        }
    }
    test::RunEnvironmentTest(options, trace, argv[2], hdr, denoise);
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << std::endl;
    return 1;
}
