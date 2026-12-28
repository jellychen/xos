/**
 * @file tracer-tests.cc
 * @brief Verify scene snapshots, CPU and GPU trace agreement, and asynchronous cancellation.
 */

#include "../../components/nerion/postprocess/pass/environment-state.h"
#include "../../components/nerion/scene/ibl/rotation.h"
#include "components/nerion/scene/camera/perspective.h"
#include "components/nerion/scene/camera/orthographic.h"
#include "components/nerion/scene/cube-render-target.h"
#include "components/nerion/scene/ibl/environment.h"
#include "components/nerion/scene/light/ambient.h"
#include "components/nerion/scene/light/directional.h"
#include "components/nerion/scene/light/hemisphere.h"
#include "components/nerion/scene/light/point.h"
#include "components/nerion/scene/light/probe.h"
#include "components/nerion/scene/light/rect-area.h"
#include "components/nerion/scene/light/spot.h"
#include "components/nerion/scene/light/sun.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/scene.h"
#include "components/nerion/tracer/trace-bsdf.h"
#include "components/nerion/tracer/trace-device.h"
#include "components/nerion/tracer/trace-device-scene.h"
#include "components/nerion/tracer/trace-display.h"
#include "components/nerion/tracer/trace-exception.h"
#include "../../components/nerion/tracer/trace-gpu-work.h"
#include "components/nerion/tracer/trace-integrator.h"
#include "components/nerion/tracer/tracer.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <future>
#include <iostream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Report an invariant that fails even in release mode.
 * @param condition Expected condition.
 * @param message Failure description.
 */
void Require(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string{message});
    }
}

/**
 * @brief Start a job and wait for its callback after modifying the captured scene.
 * @param backend Device to exercise.
 * @param cancel Whether to cancel instead of expecting an image.
 * @param denoise Whether to request OIDN for the completed test image.
 * @param size Image dimensions, increased by the performance check.
 * @param index Explicit local backend device index.
 * @param previews When supplied, collect progressive frame indices using configured edge tiles.
 * @param segments Number of longitude segments in the mesh being rendered.
 * @return Terminal result delivered by the worker.
 */
TraceResult Render(
    TraceBackend            backend,
    bool                    cancel   = false,
    bool                    denoise  = false,
    PixelSize               size     = {48, 32},
    std::optional<unsigned> index    = {},
    std::vector<unsigned>*  previews = nullptr,
    unsigned                segments = 32) {
    Scene scene;
    scene.background_ = Color{0.05f, 0.1f, 0.2f, 1};
    MeshStandardMaterial material;
    material.color_     = {0.75f, 0.15f, 0.04f, 1};
    const auto geometry = Geometry::Sphere(1, segments, segments / 2);
    const auto mesh     = scene.CreateChild<Mesh>(geometry, material);
    auto       light    = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3.0f);
    light->position_.Set(0, 1, 3);
    constexpr std::array<float, 6> kEnvironment{0.3f, 0.4f, 0.6f, 0.3f, 0.4f, 0.6f};
    static const auto environment = Environment::FromEquirectangular({2, 1}, kEnvironment);
    scene.environment_            = environment;

    PerspectiveCamera  camera;
    const TraceOptions options{
        .size_                  = size,
        .samples_per_pixel_     = cancel ? 100000u : 16u,
        .max_bounces_           = 3,
        .denoise_               = denoise,
        .backend_               = backend,
        .device_index_          = index,
        .progress_interval_spp_ = previews ? 5u : 0u,
        .tile_size_             = previews ? PixelSize{13, 9}
                        : PixelSize{}
    };
    std::promise<TraceResult> promise;
    auto                      future = promise.get_future();
    const auto                caller = std::this_thread::get_id();
    TraceCallbacks            callbacks;
    callbacks.complete_ = [caller, &promise](TraceResult result) {
        if (std::this_thread::get_id() == caller) {
            result.error_ = "Completion ran on the submitting thread";
        }
        promise.set_value(std::move(result));
    };
    if (previews) {
        callbacks.progress_ = [previews, size](const TraceProgress& preview) {
            // Record an impossible sample index to expose failure after callback exception
            // containment.
            const bool valid = preview.image_.size_ == size &&
                               preview.image_.pixels_.size() ==
                                   static_cast<std::size_t>(size.width_) * size.height_ * 4 &&
                               preview.total_samples_ == 16;
            previews->push_back(valid ? preview.completed_samples_ : 0);
        };
    }
    auto stop = Tracer::RenderAsync(scene, camera, options, callbacks);
    scene.Remove(*mesh);
    if (cancel) {
        stop.request_stop();
    }
    if (future.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        stop.request_stop();
        std::abort();
    }
    return future.get();
}

/**
 * @brief Verify output size and distinguish a lit material from the background.
 * @param result Completed render.
 */
void CheckImage(const TraceResult& result) {
    Require(result.error_.empty(), result.error_);
    Require(
        !result.cancelled_ && result.image_.size_ == PixelSize{48, 32}, "Invalid image metadata");
    Require(result.image_.pixels_.size() == 48 * 32 * 4, "Invalid RGBA8 storage");
    Require(result.linear_pixels_.size() == 48 * 32, "Invalid HDR storage");
    const auto background          = result.linear_pixels_.front();
    const auto backgroundTolerance = result.denoised_ ? 0.08f : 1e-5f;
    Require(std::abs(background.b_ - 0.2f) < backgroundTolerance, "Background color mismatch");
    const auto surface = result.linear_pixels_[16 * 48 + 24];
    Require(
        surface.r_ > 0.35f && surface.g_ < surface.r_ * 0.5f,
        "Captured material or directional light is absent");
}

/**
 * @brief Compare selected GPU outputs against the same CPU integration at a central patch.
 * @param backend Explicit backend requested on the command line.
 * @param cpu Expected CPU image.
 */
void CheckBackend(TraceBackend backend, const TraceResult& cpu) {
    const auto start   = std::chrono::steady_clock::now();
    const auto support = Tracer::CheckBackend(backend);
    Require(support.available_ && !support.devices_.empty(), support.reason_);
    const auto selected =
        backend == TraceBackend::AUTO ? std::optional<unsigned>{} : support.devices_.back().index_;
    const auto gpu = Render(backend, false, false, {48, 32}, selected);
    Require(
        gpu.device_ && (!selected || gpu.device_->index_ == *selected),
        "Actual device did not match the requested device index");
    CheckImage(gpu);
    Require(
        gpu.gpu_integration_ == (gpu.backend_ != TraceBackend::CPU),
        "A default GPU render used host integration");
    const auto seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    std::cout << "Backend " << static_cast<int>(gpu.backend_) << ": " << seconds.count() << " s\n";
    Require(
        backend == TraceBackend::AUTO || gpu.backend_ == backend,
        "Explicit backend silently changed");
    for (int y = 13; y <= 19; ++y) {
        for (int x = 20; x <= 28; ++x) {
            const auto index = static_cast<std::size_t>(y * 48 + x);
            Require(
                std::abs(cpu.linear_pixels_[index].r_ - gpu.linear_pixels_[index].r_) < 0.075f,
                "GPU path differs from the CPU reference on a stable interior patch");
        }
    }
}

/**
 * @brief Verify host information, explicit CPU selection, completed-SPP callbacks and edge tiles.
 * @param reference Untiled CPU render from the same scene and sampling seed.
 */
void CheckCapabilitiesAndProgress(const TraceResult& reference) {
    using XOS::SystemSupport;
    Require(GetTraceSupport() == SystemSupport::SUPPORTED, "Compiled tracer reported unsupported");
    const auto capabilities = Tracer::GetCapabilities();
    Require(
        !capabilities.system_name_.empty() && !capabilities.architecture_.empty() &&
            capabilities.logical_processors_ >= 1,
        "Missing current system or CPU metadata");
    const auto cpu = Tracer::CheckBackend(TraceBackend::CPU);
    Require(
        cpu.available_ && cpu.compiled_ && cpu.devices_.size() == 1,
        "CPU device is absent from the inventory");
    for (const auto& backend : capabilities.backends_) {
        Require(
            backend.compiled_ == (GetTraceSupport(backend.backend_) == SystemSupport::SUPPORTED) &&
                (backend.Support() == SystemSupport::SUPPORTED) == !backend.devices_.empty(),
            "Build and runtime trace support are inconsistent");
        for (const auto& device : backend.devices_) {
            Require(
                device.backend_ == backend.backend_ && !device.name_.empty(),
                "Unusable runtime device metadata");
            std::cout << capabilities.system_name_ << " " << capabilities.architecture_
                      << " backend " << static_cast<int>(device.backend_) << " [" << device.index_
                      << "] " << device.name_ << '\n';
        }
    }
    std::vector<unsigned> previews;
    const auto            tiled = Render(TraceBackend::CPU, false, false, {48, 32}, 0, &previews);
    CheckImage(tiled);
    Require(previews == std::vector<unsigned>{5, 10, 15}, "Wrong SPP callback cadence");
    Require(
        tiled.image_.pixels_ == reference.image_.pixels_,
        "Edge tiles changed the final sample sum");
    const auto missing = Render(TraceBackend::CPU, false, false, {48, 32}, 99);
    Require(
        !missing.error_.empty() && missing.image_.pixels_.empty(),
        "Invalid device selection silently fell back");
}

/**
 * @brief Verify initialization dispatch, structured index failure and scheduled cancellation.
 */
void CheckTraceInitialization() {
    // An absent backend must fail before capturing a scene or dispatching a CPU fallback.
    constexpr auto kUnknown = static_cast<TraceBackend>(99);
    const auto     status   = Tracer::CheckBackend(kUnknown);
    Require(
        status.Support() == XOS::SystemSupport::UNSUPPORTED && !status.compiled_ &&
            status.reason_ == "unsupported",
        "Unsupported backend advertised a device");
    std::optional<TraceInitialization> unsupported;
    const auto                         handle = Tracer::InitializeAsync(
        kUnknown,
        {},
        [&](TraceInitialization result) { unsupported = std::move(result); },
        [](std::function<void()> task) { task(); });
    Require(
        !handle.stop_requested() && unsupported && !unsupported->device_ &&
            unsupported->error_code_ == TraceError::UNSUPPORTED,
        "Initialization failed to return unsupported");
    const auto rejected = Render(kUnknown);
    Require(
        rejected.error_code_ == TraceError::UNSUPPORTED && rejected.image_.pixels_.empty(),
        "Render silently replaced an unsupported backend");
    for (const auto index : {0u, 99u}) {
        std::promise<TraceInitialization> promise;
        auto                              finished = promise.get_future();
        auto                              stop     = Tracer::InitializeAsync(
            TraceBackend::CPU, index, [&promise](TraceInitialization result) {
                promise.set_value(std::move(result));
            });
        if (finished.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
            stop.request_stop();
            std::abort();
        }
        const auto result = finished.get();
        if (index == 0) {
            Require(
                result && result.device_->backend_ == TraceBackend::CPU &&
                    result.error_code_ == TraceError::NONE,
                "CPU async initialization failed");
        } else {
            Require(
                !result.device_ && result.error_code_ == TraceError::DEVICE_UNAVAILABLE,
                "Async initialization did not report an invalid GPU index");
        }
    }
    std::function<void()>              queued;
    std::optional<TraceInitialization> cancelled;
    auto                               stop = Tracer::InitializeAsync(
        [&](TraceInitialization result) { cancelled = std::move(result); },
        [&](std::function<void()> task) { queued = std::move(task); });
    Require(queued && !cancelled, "Automatic initialization did not defer to the host scheduler");
    stop.request_stop();
    queued();
    Require(
        cancelled && cancelled->cancelled_ && !cancelled->device_ &&
            cancelled->error_code_ == TraceError::NONE,
        "Cancellation before initialization did not produce a cancelled terminal callback");
}

/**
 * @brief Verify that the shortest render overload reports a complete image.
 */
void CheckDefaultTrace() {
    Scene scene;
    scene.background_ = Color{0.25f, 0.5f, 0.75f, 1};
    OrthographicCamera        camera{-1, 1, 1, -1};
    std::promise<TraceResult> completion;
    auto                      done = completion.get_future();
    auto                      stop = Tracer::RenderAsync(
        scene, camera, [&](TraceResult result) { completion.set_value(std::move(result)); });
    if (done.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        stop.request_stop();
        std::abort();
    }
    const auto result = done.get();
    Require(bool(result) && result.image_.size_ == TraceOptions{}.size_, result.error_);
    const auto color = result.linear_pixels_.front();
    Require(color.b_ == 0.75f && color.a_ == 1, "Default render changed the background");
}

/**
 * @brief Compare the optimized transfer against the sRGB curve across bytes and boundaries.
 */
void CheckTraceDisplayTransfer() {
    const auto check = [](float linear) {
        const auto srgb = linear <= 0.0031308f ? linear * 12.92f
                                               : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        Require(
            Detail::EncodeTraceSrgb(linear) == std::lround(srgb * 255),
            "Trace display lookup changed an sRGB byte");
    };
    for (unsigned i = 0; i <= 131072; ++i) {
        check(static_cast<float>(i) / 131072);
    }
    for (unsigned i = 0; i < 255; ++i) {
        const auto srgb = (i + 0.5f) / 255;
        auto linear = srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
        for (int step = 0; step < 8; ++step) {
            linear = std::nextafter(linear, 0.0f);
        }
        for (int step = 0; step <= 16; ++step) {
            check(linear);
            linear = std::nextafter(linear, 1.0f);
        }
    }
}

/**
 * @brief Verify that each additional PBR lobe changes the shared reflection response.
 */
void CheckPbrLobes() {
    using Detail::EvaluateTraceReflection;
    Detail::TraceSurface surface{
        .normal_    = {0, 0, 1},
        .geometric_ = {0, 0, 1},
        .color_     = {0.52f, 0.36f, 0.23f},
        .specular_  = glm::vec3{0.04f},
        .roughness_ = 0.5f
    };
    const auto view  = glm::normalize(glm::vec3{2.0f, 0, 1});
    const auto light = glm::normalize(glm::vec3{1.2f, 0, 1});
    float      pdf{};
    const auto base            = EvaluateTraceReflection(surface, view, light, pdf);
    surface.diffuse_roughness_ = 0.8f;
    const auto rough           = EvaluateTraceReflection(surface, view, light, pdf);
    Require(std::abs(rough.r - base.r) > 0.001f, "Authored diffuse roughness has no effect");
    surface.sheen_           = {0.8f, 0, 0};
    surface.sheen_roughness_ = 0.6f;
    const auto sheen         = EvaluateTraceReflection(surface, view, light, pdf);
    Require(rough.g - sheen.g > 0.001f, "Sheen did not attenuate its base layer");
    surface.coat_           = 1;
    surface.coat_roughness_ = 0.3f;
    surface.coat_normal_    = surface.normal_;
    const auto coat         = EvaluateTraceReflection(surface, view, light, pdf);
    const auto plainPdf     = pdf;
    surface.coat_normal_    = glm::normalize(view + light);
    const auto tilted       = EvaluateTraceReflection(surface, view, light, pdf);
    Require(
        tilted.r - coat.r > 0.05f && pdf > plainPdf,
        "A tilted clearcoat did not move the reflection and its sampling density together");
}

/**
 * @brief Wait for a small scene's complete linear render.
 * @param scene Fixture scene.
 * @param camera Camera observing the fixture.
 * @param options Sampling settings.
 * @param expected Expected render status.
 * @return Terminal result matching the expected status.
 */
TraceResult RenderFixture(
    const Scene&        scene,
    const Camera&       camera,
    const TraceOptions& options,
    TraceError          expected = TraceError::NONE) {
    std::promise<TraceResult> promise;
    auto                      completed = promise.get_future();
    auto stop = Tracer::RenderAsync(scene, camera, options, [&promise](TraceResult result) {
        promise.set_value(std::move(result));
    });
    if (completed.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        stop.request_stop();
        std::abort();
    }
    auto result = completed.get();
    Require(
        result.error_code_ == expected,
        result.error_.empty() ? "Unexpected trace status" : result.error_);
    Require(
        !result.cancelled_ &&
            (expected != TraceError::NONE || result.image_.size_ == options.size_),
        "Fixture did not return the expected image");
    return result;
}

/**
 * @brief Skip a rejected crossing exactly at the camera without repeatedly hitting it at zero.
 * @param backend Path integrator to exercise.
 */
void CheckZeroDistanceCrossing(TraceBackend backend) {
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1, 0, 10};
    camera.position_.Set(0, 0, 1);
    const auto        plane = Geometry::Plane(4, 4);
    MeshBasicMaterial rejected{
        {1, 0, 0, 1}
    };
    rejected.side_ = MaterialSide::BACK;
    scene.CreateChild<Mesh>(plane, rejected)->position_.Set(0, 0, 1);
    scene.CreateChild<Mesh>(
        plane,
        MeshBasicMaterial{
            {0, 1, 0, 1}
    });
    const TraceOptions options{
        .size_                    = {2, 2},
        .samples_per_pixel_       = 1,
        .max_bounces_             = 0,
        .backend_                 = backend,
        .require_gpu_integration_ = backend != TraceBackend::CPU
    };
    const auto result = RenderFixture(scene, camera, options);
    for (const auto& pixel : result.linear_pixels_) {
        Require(
            pixel.r_ == 0 && pixel.g_ == 1 && pixel.b_ == 0 && pixel.a_ == 1,
            "A rejected hit at the ray origin hid the next surface");
    }
}

/**
 * @brief Check a pixel's exact 4x4 stratification and both GPU vertex-color layouts.
 * @param backend Path integration backend to exercise.
 */
void CheckStratifiedCoverage(TraceBackend backend) {
    Scene              scene;
    OrthographicCamera camera{-1, 1, 1, -1};
    camera.position_.Set(0, 0, 3);
    scene.CreateChild<Mesh>(
        Geometry::Plane(4, 4),
        MeshBasicMaterial{
            {0, 0, 0, 1}
    });
    const auto cell    = Geometry::Plane(0.5f, 0.5f);
    auto       colored = std::make_shared<Geometry>(
        std::vector<Vertex>{cell->Vertices().begin(), cell->Vertices().end()},
        std::vector<std::uint32_t>{cell->Indices().begin(), cell->Indices().end()},
        std::vector<SkinVertex>{},
        std::vector<MorphTarget>{},
        std::vector<Geometry::SecondaryUv>{},
        std::vector<Color>(cell->Vertices().size(), Color{1, 0.5f, 0.25f, 1}));
    scene
        .CreateChild<Mesh>(
            colored,
            MeshBasicMaterial{
                {1, 1, 1, 1}
    })
        ->position_.Set(-0.75f, 0.75f, 0.5f);
    TraceOptions options{
        .size_              = {1, 1},
        .samples_per_pixel_ = 16,
        .max_bounces_       = 0,
        .gpu_batch_size_    = 3,
        .backend_           = backend
    };
    for (const auto seed : {1u, 97531u}) {
        options.seed_    = seed;
        const auto pixel = RenderFixture(scene, camera, options).linear_pixels_.front();
        Require(
            std::abs(pixel.r_ - 1.f / 16) < 1e-6f && std::abs(pixel.g_ - 0.5f / 16) < 1e-6f &&
                std::abs(pixel.b_ - 0.25f / 16) < 1e-6f && pixel.a_ == 1,
            "Subpixel stratification or mixed vertex colors changed the covered area");
    }
}

/**
 * @brief Verify the storage saved by absent vertex colors and shared sky and IBL images.
 */
void CheckPackedTraceStorage() {
    using namespace Detail;
    Scene scene;
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), MeshLambertMaterial{});
    scene.environment_ = Environment::FromEquirectangular({1, 1}, std::array{2.f, 3.f, 4.f});
    scene.background_environment_ = scene.environment_;
    auto            capture       = CaptureTraceScene(scene, OrthographicCamera{}, TraceOptions{});
    TraceStopSource stop;
    PrepareTraceGeometry(capture, stop.get_token());
    std::string_view reason;
    auto             packed = PackTraceDeviceScene(capture, stop.get_token(), reason);
    Require(
        packed && packed->vertices_.size() == capture.vertices_.size() &&
            packed->faces_[1].w == 0 && packed->environment_ &&
            packed->sky_ == packed->environment_,
        "Uncolored geometry or a shared atlas was expanded in the GPU scene");
    std::vector<std::byte> bytes(PackTraceDeviceStorage(*packed));
    PackTraceDeviceStorage(*packed, bytes);
    std::array<std::uint32_t, 12> header{};
    std::memcpy(header.data(), bytes.data(), sizeof(header));
    Require(
        header[6] == header[7] && header[8] == header[10] && header[9] == header[11],
        "Sky and lighting bindings did not reference the shared atlas");
    packed->sky_        = std::make_shared<Texture>(Image{
               {1, 1},
               {0, 128, 255, 255}
    });
    const auto distinct = PackTraceDeviceStorage(*packed);
    Require(
        distinct == bytes.size() + packed->sky_->PixelBytes().size(),
        "Distinct sky storage was aliased with the lighting texture");
}

/**
 * @brief Check finite HDR, straight alpha and the terminal error for radiance overflow.
 * @param backend Transport backend under test.
 */
void CheckNumericalRange(TraceBackend backend) {
    Scene                    scene;
    const OrthographicCamera camera{-1, 1, 1, -1};
    const TraceOptions       options{
              .size_              = {11, 9},
              .samples_per_pixel_ = 8,
              .max_bounces_       = 0,
              .exposure_          = 32,
              .backend_           = backend,
              .tile_size_         = { 7, 5}
    };
    scene.background_ = Color{5e30f, 0, 0, 0.5f};
    const auto bright = RenderFixture(scene, camera, options);
    Require(
        bright.gpu_integration_ == (backend != TraceBackend::CPU), "HDR fixture changed backend");
    for (std::size_t i = 0; i < bright.linear_pixels_.size(); ++i) {
        const auto pixel = bright.linear_pixels_[i];
        Require(
            std::abs(pixel.r_ / 5e30f - 1) < 1e-6f && pixel.a_ == 0.5f,
            "Bright radiance or coverage changed during normalization");
        const auto* rgba = bright.image_.pixels_.data() + 4 * i;
        Require(
            rgba[0] == 255 && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == 128,
            "Bright HDR exposure did not produce stable RGBA8 bytes");
    }

    auto filter = options;
    for (const auto strength : {-1.f, std::numeric_limits<float>::quiet_NaN()}) {
        filter.filter_glossy_ = strength;
        const auto rejected   = RenderFixture(scene, camera, filter, TraceError::INVALID_INPUT);
        Require(rejected.linear_pixels_.empty(), "Invalid glossy filtering produced a frame");
    }
    scene.background_->r_ = std::numeric_limits<float>::max();
    const auto overflow   = RenderFixture(scene, camera, options, TraceError::NUMERICAL_FAILURE);
    Require(
        !overflow && overflow.image_.pixels_.empty() && overflow.linear_pixels_.empty(),
        "Numeric overflow published a successful or partial image");
    scene.background_->r_ = std::numeric_limits<float>::quiet_NaN();
    const auto invalid    = RenderFixture(scene, camera, options, TraceError::INVALID_INPUT);
    Require(!invalid && invalid.linear_pixels_.empty(), "Non-finite input published an image");
}

/**
 * @brief Verify that the same direct irradiance calculation works well below display black.
 * @param backend Transport backend under test.
 */
void CheckDimLighting(TraceBackend backend) {
    Scene               scene;
    MeshLambertMaterial matte;
    matte.color_ = {0.8f, 0.4f, 0.1f, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(3, 3), matte);
    auto light = scene.CreateChild<DirectionalLight>();
    light->position_.Set(0, 0, 1);
    const OrthographicCamera camera{-1, 1, 1, -1};
    const TraceOptions       options{
              .size_ = {7, 5},
                .samples_per_pixel_ = 3, .max_bounces_ = 0, .backend_ = backend
    };
    const auto      bright = RenderFixture(scene, camera, options);
    constexpr float scale  = 1e-24f;
    light->intensity_      = scale;
    const auto dim         = RenderFixture(scene, camera, options);
    for (std::size_t i = 0; i < dim.linear_pixels_.size(); ++i) {
        const auto r = bright.linear_pixels_[i].r_;
        const auto d = dim.linear_pixels_[i].r_;
        Require(
            r > 0.1f && std::abs(d / scale - r) < 1e-6f,
            "Dim direct lighting changed brightness or disappeared");
    }
    std::cout << "Backend " << static_cast<int>(backend)
              << " dim-light red: " << dim.linear_pixels_.front().r_ << '\n';
}

/**
 * @brief Verify that a power-of-two prefix visits each direct light equally for every pixel.
 * @param backend Transport backend under test.
 */
void CheckStratifiedLights(TraceBackend backend) {
    Scene               scene;
    MeshLambertMaterial matte;
    matte.color_ = {0.8f, 0.4f, 0.2f, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), matte);
    auto red  = scene.CreateChild<DirectionalLight>(Color{1, 0, 0, 1}, 2);
    auto blue = scene.CreateChild<DirectionalLight>(Color{0, 0, 1, 1}, 1);
    red->position_.Set(0, 0, 1);
    blue->position_.Set(0, 0, 1);
    const OrthographicCamera camera{-1, 1, 1, -1};
    const TraceOptions       options{
              .size_ = {9, 7},
                .samples_per_pixel_ = 8, .max_bounces_ = 0, .backend_ = backend
    };
    const auto result = RenderFixture(scene, camera, options);
    for (const auto pixel : result.linear_pixels_) {
        constexpr auto pi = std::numbers::pi_v<float>;
        Require(
            std::abs(pixel.r_ - 1.6f / pi) < 1e-6f && pixel.g_ == 0 &&
                std::abs(pixel.b_ - 0.2f / pi) < 1e-6f && pixel.a_ == 1,
            "The first eight paths did not sample the two lights equally");
    }
}

/**
 * @brief Verify that a rectangular light illuminates its negative-Z face only.
 * @param backend Transport backend under test.
 */
void CheckRectAreaOrientation(TraceBackend backend = TraceBackend::CPU) {
    Scene               scene;
    MeshLambertMaterial matte;
    matte.color_ = {0.7f, 0.7f, 0.7f, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), matte);
    auto light = scene.CreateChild<RectAreaLight>(Color{1, 1, 1, 1}, 4, 2, 2);
    light->position_.Set(0, 0, 2);
    const OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    TraceOptions             options{
                    .size_ = {3, 3},
                      .samples_per_pixel_ = 32, .max_bounces_ = 0, .backend_ = backend
    };
    light->LookAt(0, 0, 0);
    const auto front = RenderFixture(scene, camera, options);
    light->LookAt(0, 0, 4);
    const auto back = RenderFixture(scene, camera, options);
    for (std::size_t i = 0; i < front.linear_pixels_.size(); ++i) {
        Require(
            front.linear_pixels_[i].r_ > 0.25f && back.linear_pixels_[i].r_ == 0,
            "A rectangular light projected onto its non-emitting side");
    }
    if (backend != TraceBackend::CPU) {
        Require(front.gpu_integration_, "Rectangular lighting used host integration");
        options.backend_ = TraceBackend::CPU;
        light->LookAt(0, 0, 0);
        const auto reference = RenderFixture(scene, camera, options);
        for (std::size_t i = 0; i < front.linear_pixels_.size(); ++i) {
            Require(
                std::abs(front.linear_pixels_[i].r_ - reference.linear_pixels_[i].r_) < 2e-5f,
                "Device rectangle changed the CPU irradiance or random sample positions");
        }
    }
}

/**
 * @brief Exercise all analytic light node families on the selected backend.
 * @param backend Transport backend under test.
 */
void CheckLightInventory(TraceBackend backend) {
    const OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    const TraceOptions       options{
              .size_ = {3, 3},
                .samples_per_pixel_ = 16, .max_bounces_ = 0, .backend_ = backend
    };
    const auto sample = [&](std::string_view name, const auto& add) {
        Scene scene;
        scene.CreateChild<Mesh>(Geometry::Plane(3, 3), MeshLambertMaterial{});
        add(scene);
        const auto result = RenderFixture(scene, camera, options);
        const auto pixel  = result.linear_pixels_[4];
        Require(pixel.r_ > 0.01f && pixel.a_ == 1, name);
    };
    sample(
        "AmbientLight did not contribute", [](Scene& scene) { scene.CreateChild<AmbientLight>(); });
    sample("DirectionalLight did not contribute", [](Scene& scene) {
        scene.CreateChild<DirectionalLight>()->position_.Set(0, 0, 2);
    });
    sample("HemisphereLight did not contribute", [](Scene& scene) {
        scene.CreateChild<HemisphereLight>(Color{1, 0.5f, 0, 1}, Color{0, 0, 1, 1})
            ->position_.Set(0, 0, 2);
    });
    sample("LightProbe did not contribute", [](Scene& scene) {
        SphericalHarmonics3 sh;
        sh.coefficients_[0] = {1, 1, 1};
        sh.coefficients_[2] = {0.4f, 0.2f, 0.1f};
        scene.CreateChild<LightProbe>(sh);
    });
    sample("PointLight did not contribute", [](Scene& scene) {
        scene.CreateChild<PointLight>()->position_.Set(0, 0, 2);
    });
    sample("RectAreaLight did not contribute", [](Scene& scene) {
        auto light = scene.CreateChild<RectAreaLight>();
        light->position_.Set(0, 0, 2);
        light->LookAt(0, 0, 0);
    });
    sample("SpotLight did not contribute", [](Scene& scene) {
        scene.CreateChild<SpotLight>()->position_.Set(0, 0, 2);
    });
    sample("SunLight did not contribute", [](Scene& scene) {
        scene.CreateChild<SunLight>()->position_.Set(0, 0, 2);
    });
}

/**
 * @brief Exercise inverse-square attenuation and the early range and cone exits.
 * @param backend Transport backend under test.
 */
void CheckPunctualBoundaries(TraceBackend backend) {
    Scene scene;
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), MeshLambertMaterial{});
    const OrthographicCamera camera{-0.005f, 0.005f, 0.005f, -0.005f};
    const TraceOptions       options{
              .size_ = {1, 1},
                .samples_per_pixel_ = 4, .max_bounces_ = 0, .backend_ = backend
    };
    const auto point = scene.CreateChild<PointLight>(Color{1, 1, 1, 1}, 4);
    point->position_.Set(0, 0, 2);
    const auto near     = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    point->position_.z_ = 4;
    const auto far      = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    point->distance_    = 3;
    const auto outside  = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    scene.Remove(*point);
    const auto spot = scene.CreateChild<SpotLight>(Color{1, 1, 1, 1}, 4);
    spot->position_.Set(0, 0, 2);
    const auto aimed = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    spot->target_.Set(2, 0, 2);
    const auto turned = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    Require(
        std::abs(near - 1 / std::numbers::pi_v<float>) < 1e-5f &&
            std::abs(near - far * 4) < 1e-5f && std::abs(near - aimed) < 1e-5f && outside == 0 &&
            turned == 0,
        "Punctual attenuation, cutoff distance or spot cone response changed");

    /*
     * At this offset the ray lies inside the feathered region of both
     * presets. The high quality preset interpolates in solid angle.
     */
    spot->angle_    = 0.65f;
    spot->penumbra_ = 0.5f;
    spot->target_.Set(2.0f * std::tan(0.49f), 0, 0);
    scene.SetHighQualityRendering(false);
    const auto angular = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    scene.SetHighQualityRendering(true);
    const auto solid = RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    Require(
        angular > 0 && solid > 1.2f * angular && solid <= aimed,
        "Trace capture lost the selected spotlight falloff");
}

/**
 * @brief Render every built-in mesh material through its supported backend path.
 * @param backend Transport backend under test.
 */
void CheckMaterialInventory(TraceBackend backend) {
    const std::array<MeshMaterial, 10> materials{
        MeshBasicMaterial{},
        MeshStandardMaterial{},
        MeshPhongMaterial{},
        MeshLambertMaterial{},
        MeshToonMaterial{},
        MeshNormalMaterial{},
        MeshMatcapMaterial{},
        ShadowMaterial{},
        MeshDepthMaterial{},
        SpriteMaterial{}};
    const OrthographicCamera camera{-0.1f, 0.1f, 0.1f, -0.1f};
    const TraceOptions       options{
              .size_ = {3, 3},
                .samples_per_pixel_ = 4, .max_bounces_ = 1, .backend_ = backend
    };
    for (std::size_t i = 0; i < materials.size(); ++i) {
        Scene scene;
        scene.background_ = Color{0.12f, 0.18f, 0.24f, 1};
        scene.CreateChild<Mesh>(Geometry::Plane(3, 3), materials[i]);
        scene.CreateChild<DirectionalLight>()->position_.Set(0, 0, 3);
        const auto expected = backend == TraceBackend::CPU || i < 5
                                  ? TraceError::NONE
                                  : TraceError::INTEGRATION_UNAVAILABLE;
        const auto result   = RenderFixture(scene, camera, options, expected);
        if (expected == TraceError::NONE) {
            const auto pixel = result.linear_pixels_[4];
            Require(
                pixel.a_ == 1 && std::isfinite(pixel.r_ + pixel.g_ + pixel.b_),
                "A built-in material returned invalid radiance or coverage");
        }
    }
}

/**
 * @brief Verify angle conversions and the independent lifetime of temporal lighting and sky data.
 */
void CheckPanoramaRotations() {
    PanoramaRotation pose{0.27f, -0.6f, 0.8f, EulerOrder::ZXY};
    const auto       original = Detail::EnvironmentToWorld(pose);

    /*
     * Either sign of a unit quaternion describes the same physical orientation.
     */
    for (const auto order :
         {EulerOrder::XYZ,
          EulerOrder::XZY,
          EulerOrder::YXZ,
          EulerOrder::YZX,
          EulerOrder::ZYX,
          EulerOrder::ZXY}) {
        pose.Reorder(order);
        Require(
            pose.order_ == order &&
                std::abs(glm::dot(original, Detail::EnvironmentToWorld(pose))) > 0.99999f,
            "Reordering the panorama moved a light source");
    }

    /*
     * A yaw animation must leave the other axes and the authored order intact.
     */
    pose.Set(0.25f, 0, -0.5f);
    pose = 1;
    pose += 0.25f;
    pose -= 0.5f;
    const PanoramaRotation expected{0.25f, 0.75f, -0.5f, EulerOrder::ZXY};
    Require(pose == expected && float(pose) == 0.75f, "Legacy yaw modified another component");

    /*
     * An invalid absolute edit must not leave a partially updated orientation.
     */
    const auto reject = [&](auto edit) {
        try {
            edit();
        } catch (const std::invalid_argument&) {
            Require(pose == expected, "Invalid input corrupted the previous orientation");
            return;
        }
        throw std::runtime_error("Invalid panorama orientation was accepted");
    };
    reject([&] { pose.SetFromAxisAngle({}, 1); });
    reject([&] { pose.SetFromAxisAngle({1, 0, 0}, std::numeric_limits<float>::infinity()); });
    reject([&] { pose.SetFromQuaternion({}); });
    reject([&] { pose.SetFromQuaternion({0, std::numeric_limits<float>::quiet_NaN(), 0, 1}); });
    pose = {};
    Require(pose == PanoramaRotation{}, "Reset retained a tilt or non-default order");

    /*
     * The inverse quaternion's two tilt components can cancel at a pole. Decode the
     * actual packed representation as a shader would to detect a half-angle error.
     */
    const auto packed = Detail::EnvironmentLookup({0.73f, std::numbers::pi_v<float> / 2, -0.73f});
    const auto ray    = packed.z == 0 && packed.w == 0
                            ? glm::vec3{packed.y, 0, packed.x}
                            : glm::quat{packed.x, packed.z, packed.y, packed.w} * glm::vec3{0, 0, 1};
    Require(glm::length(ray - glm::vec3{-1, 0, 0}) < 1e-5f, "Incorrect packed lookup at a pole");

    /*
     * Changing only the visible sky must not invalidate indirect light accumulated by a view.
     */
    Scene scene;
    scene.environment_ = Environment::FromEquirectangular({1, 1}, std::array{1.0f, 1.0f, 1.0f});
    scene.background_environment_ = scene.environment_;
    scene.environment_rotation_   = expected;
    scene.background_rotation_    = scene.environment_rotation_;
    using Detail::EnvironmentState;
    const auto light                  = EnvironmentState::Capture(scene, false);
    const auto color                  = EnvironmentState::Capture(scene, true);
    scene.background_rotation_.order_ = EulerOrder::XYZ;
    Require(
        light == EnvironmentState::Capture(scene, false) &&
            color != EnvironmentState::Capture(scene, true),
        "Sky order did not invalidate just the final color history");
    scene.environment_rotation_.order_ = EulerOrder::ZYX;
    Require(light != EnvironmentState::Capture(scene, false), "Stale IBL history after order edit");
}

/**
 * @brief Check constant IBL, rotated HDR and RGBM skies, and live-capture diagnostics.
 * @param backend Transport backend under test.
 */
void CheckEnvironmentInventory(TraceBackend backend) {
    const OrthographicCamera camera{-0.05f, 0.05f, 0.05f, -0.05f};
    const TraceOptions       options{
              .size_ = {3, 3},
                .samples_per_pixel_ = 4, .max_bounces_ = 1, .backend_ = backend
    };
    Scene               diffuse;
    MeshLambertMaterial matte;
    matte.color_ = {0.5f, 0.25f, 0.125f, 1};
    diffuse.CreateChild<Mesh>(Geometry::Plane(3, 3), matte);
    diffuse.environment_ =
        Environment::FromEquirectangular({1, 1}, std::array{16.0f, 16.0f, 16.0f});
    const auto constant = RenderFixture(diffuse, camera, options);
    for (auto pixel : constant.linear_pixels_) {
        Require(
            std::abs(pixel.r_ - 8) < 3e-4f && std::abs(pixel.g_ - 4) < 3e-4f &&
                std::abs(pixel.b_ - 2) < 3e-4f,
            "Analytic constant IBL changed diffuse energy");
    }

    Scene                                             sky;
    constexpr PixelSize                               size{32, 16};
    std::array<float, size.width_ * size.height_ * 3> panorama{};
    for (const auto peak : {3.0f, 32.0f}) {
        for (unsigned i = 0; i < panorama.size() / 3; ++i) {
            const auto red      = i % size.width_ < size.width_ / 2;
            panorama[3 * i]     = red ? peak : 0.1f;
            panorama[3 * i + 1] = i / size.width_ < size.height_ / 2 ? peak : 0.1f;
            panorama[3 * i + 2] = red ? 0.1f : peak;
        }
        sky.background_environment_ =
            Environment::FromEquirectangular(size, panorama, Environment::Resolution::COMPACT);
        sky.SetBackgroundRotation({});
        const auto a             = RenderFixture(sky, camera, options).linear_pixels_[4];
        sky.background_rotation_ = std::numbers::pi_v<float>;
        const auto b             = RenderFixture(sky, camera, options).linear_pixels_[4];
        Require(
            a.r_ > peak * 0.8f && a.b_ < peak * 0.2f && b.b_ > peak * 0.8f && b.r_ < peak * 0.2f,
            "Environment rotation or HDR decoder changed sky radiance");
        /*
         * Inverse X rotation maps the camera's -Z ray to opposite poles.
         * Check the sign explicitly because a half turn cannot detect it.
         */
        constexpr float halfPi = std::numbers::pi_v<float> * 0.5f;
        sky.SetBackgroundRotation({-halfPi, 0, 0});
        const auto north = RenderFixture(sky, camera, options).linear_pixels_[4];
        sky.SetBackgroundRotation({halfPi, 0, 0});
        const auto south = RenderFixture(sky, camera, options).linear_pixels_[4];
        Require(north.g_ > peak * 0.8f && south.g_ < peak * 0.2f,
                "Path tracing ignored or inverted the panorama pitch");
    }
    /*
     * The receiver remains visible to the camera inside a closed box, but
     * no direct environment ray can leave the box. A missing shadow query
     * would illuminate this surface even with secondary paths disabled.
     */
    Scene enclosure;
    enclosure.environment_ = sky.background_environment_;
    enclosure.SetEnvironmentRotation({0.41f, -0.87f, 0.18f});
    enclosure.CreateChild<Mesh>(Geometry::Plane(8, 8), matte);
    OrthographicCamera inside{-0.1f, 0.1f, 0.1f, -0.1f};
    inside.position_.Set(0, 0, 1);
    auto direct               = options;
    direct.max_bounces_       = 0;
    direct.samples_per_pixel_ = 64;
    const auto open = RenderFixture(enclosure, inside, direct);
    Require(open.linear_pixels_[4].r_ > 0.01f, "Unoccluded environment did not reach the receiver");
    matte.side_ = MaterialSide::DOUBLE;
    enclosure.CreateChild<Mesh>(Geometry::Box(10, 10, 10), matte);
    const auto closed = RenderFixture(enclosure, inside, direct);
    for (const auto& pixel : closed.linear_pixels_) {
        Require(
            pixel.a_ == 1.0f && std::max({pixel.r_, pixel.g_, pixel.b_}) < 1e-6f,
            "Environment shadow escaped a closed box");
    }

    sky.background_environment_ = Environment::Studio();
    sky.background_blurriness_  = 0.45f;
    Require(
        RenderFixture(sky, camera, options).linear_pixels_[4].a_ == 1,
        "The studio environment did not produce an opaque blurred sky");
    CubeRenderTarget live{8, true};
    sky.background_environment_ = live.GetEnvironment();
    (void)RenderFixture(sky, camera, options, TraceError::INTEGRATION_UNAVAILABLE);
}

/**
 * @brief Check progress accounting and early termination with mixed tile variance.
 * @param backend Transport backend under test.
 */
void CheckAdaptivePrecision(TraceBackend backend) {
    Scene scene;
    scene.background_ = Color{0.08f, 0.11f, 0.17f, 0.3f};
    const OrthographicCamera camera{-1, 1, 0.25f, -0.25f};
    const TraceOptions       options{
              .size_                  = {16, 4},
              .samples_per_pixel_     = 64,
              .max_bounces_           = 0,
              .backend_               = backend,
              .progress_interval_spp_ = 5,
              .tile_size_             = { 4, 4},
              .noise_threshold_       = 0.0001f,
              .min_samples_per_pixel_ = 12
    };
    const auto flat = RenderFixture(scene, camera, options);
    Require(
        flat.sampling_.target_met_ && flat.sampling_.min_spp_ >= 12 &&
            flat.sampling_.max_spp_ < 64 && std::abs(flat.linear_pixels_[0].a_ - 0.3f) < 1e-6f,
        "A constant image did not stop at its precision target and preserve coverage");
    auto automatic                   = options;
    automatic.size_                  = {69, 21};
    automatic.tile_size_             = {};
    automatic.min_samples_per_pixel_ = 8;
    automatic.adaptive_batch_spp_    = 2;
    const auto coalesced             = RenderFixture(scene, camera, automatic);
    Require(
        coalesced.sampling_.target_met_ && coalesced.sampling_.max_spp_ == 10 &&
            coalesced.sampling_.paths_ == 10 * 69 * 21,
        "Automatic tiles or the configured convergence batch changed the fixed-color sample count");
    for (auto pixel : coalesced.linear_pixels_) {
        Require(
            std::abs(pixel.r_ - 0.08f) < 1e-6f && std::abs(pixel.a_ - 0.3f) < 1e-6f,
            "A grouped GPU dispatch missed pixels or changed their normalization");
    }

    scene
        .CreateChild<Mesh>(
            Geometry::Plane(0.53f, 1),
            MeshBasicMaterial{
                Color{1, 0, 0, 1}
    })
        ->position_.Set(0.61f, 0, 0);
    std::promise<TraceResult>  completed;
    auto                       ready = completed.get_future();
    std::vector<TraceProgress> previews;
    TraceCallbacks             callbacks;
    callbacks.progress_ = [&](const TraceProgress& preview) { previews.push_back(preview); };
    callbacks.complete_ = [&](TraceResult result) { completed.set_value(std::move(result)); };
    auto stop           = Tracer::RenderAsync(scene, camera, options, callbacks);
    if (ready.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        stop.request_stop();
        std::abort();
    }
    const auto mixed = ready.get();
    const auto quiet = RenderFixture(scene, camera, options);
    Require(
        mixed && !mixed.sampling_.target_met_ && mixed.sampling_.max_spp_ == 64 &&
            mixed.sampling_.min_spp_ < 64 && mixed.sampling_.paths_ < 64 * 16 * 4,
        "The adaptive job did not retire flat tiles while keeping the noisy edge active");
    Require(!previews.empty(), "Adaptive sampling did not report progress");
    Require(
        quiet.sampling_.paths_ == mixed.sampling_.paths_ &&
            quiet.sampling_.converged_pixels_ == mixed.sampling_.converged_pixels_,
        "Preview cadence changed the adaptive stopping decisions");
    for (std::size_t i = 0; i < quiet.linear_pixels_.size(); ++i) {
        const auto a = quiet.linear_pixels_[i];
        const auto b = mixed.linear_pixels_[i];
        Require(
            std::abs(a.r_ - b.r_) < 1e-5f && std::abs(a.g_ - b.g_) < 1e-5f &&
                std::abs(a.b_ - b.b_) < 1e-5f && std::abs(a.a_ - b.a_) < 1e-6f,
            "Preview cadence changed the resolved adaptive image");
    }
    std::uint64_t lastPaths{};
    for (const auto& preview : previews) {
        Require(
            preview.completed_samples_ % 5 == 0 && preview.total_samples_ == 64 &&
                preview.sampling_.paths_ > lastPaths &&
                std::abs(int(preview.image_.pixels_[3]) - 77) <= 1,
            "Adaptive progress cadence, path counts or per-tile alpha normalization failed");
        lastPaths = preview.sampling_.paths_;
    }
    std::cout << "Backend " << static_cast<int>(backend) << " adaptive paths "
              << mixed.sampling_.paths_ << "/4096\n";
}

/**
 * @brief Compare compacted pixels with a dense render including both edges of a narrow stripe.
 * @param backend Path integration backend.
 */
void CheckAdaptivePixelOrder(TraceBackend backend) {
    Scene scene;
    scene.background_ = Color{0, 1, 0, 1};
    const OrthographicCamera camera{-9.5f, 9.5f, 3.5f, -3.5f};
    scene.CreateChild<Mesh>(
        Geometry::Plane(8, 10),
        MeshBasicMaterial{
            {1, 0, 0, 1}
    });
    TraceOptions options{
        .size_                    = {19, 7},
        .samples_per_pixel_       = 16,
        .max_bounces_             = 0,
        .gpu_batch_size_          = 11,
        .backend_                 = backend,
        .require_gpu_integration_ = backend != TraceBackend::CPU
    };
    const auto dense               = RenderFixture(scene, camera, options);
    options.tile_size_             = {1, 1};
    options.noise_threshold_       = 0.0001f;
    options.min_samples_per_pixel_ = 4;
    options.adaptive_batch_spp_    = 1;
    const auto sparse              = RenderFixture(scene, camera, options);
    Require(
        sparse.sampling_.converged_pixels_ == 17 * 7 &&
            sparse.sampling_.paths_ == 7 * (17 * 5 + 2 * 16),
        "Subpixel edges did not retain their full sampling interval");
    Require(
        sparse.image_.pixels_ == dense.image_.pixels_,
        "Compaction changed the indexed camera samples or the destination pixel");

    // The last eleven samples fit in a single workgroup for each remaining edge pixel.
    options.gpu_batch_size_     = 1024;
    options.adaptive_batch_spp_ = 11;
    const auto grouped          = RenderFixture(scene, camera, options);
    Require(
        grouped.sampling_.paths_ == sparse.sampling_.paths_ &&
            grouped.image_.pixels_ == sparse.image_.pixels_,
        "Parallel samples changed the sparse pass or its subpixel coverage");
}

/**
 * @brief Verify plane offsets, weighted progressive passes and compacted pixel indices.
 */
void CheckDenoiseGuideLayout() {
    TraceOptions         options;
    Detail::TraceGpuWork work{options};
    Require(
        work.OutputCount(2) == 2 && work.LightWord(7) == 7,
        "A render without guides reserved extra GPU storage");

    Detail::TraceGuides guides;
    guides.albedo_.assign(8, Color{0, 0, 0, 0});
    guides.normal_.assign(8, Color{0, 0, 0, 0});
    work.SetGuides(guides, 4);
    Require(
        work.OutputCount(2) == 6 && work.LightWord(7) == 0x80000007u,
        "The guide planes changed the encoded light count");

    /*
     * Red and green sum to two hits each. The first submission covers
     * a narrow column, then only one of those pixels is sampled again.
     */
    const std::array<glm::vec4, 6> planes{
        glm::vec4{8}, glm::vec4{9}, glm::vec4{2, 0, 0, 0}, glm::vec4{0, 2, 0, 0},
        glm::vec4{-2, 0, 0, 0}, glm::vec4{0, 0, 2, 0}};
    work.AccumulateGuides(1, {1, 2}, 4, planes.data());
    const std::array<std::uint32_t, 2> indices{5, 2};
    work.SetPixelIndices(indices);
    work.AccumulateGuides(0, {2, 1}, 4, planes.data());
    Require(
        guides.albedo_[1].r_ == 0.5f && guides.albedo_[5].r_ == 0.5f &&
            guides.albedo_[5].g_ == 0.5f && guides.albedo_[2].g_ == 0.5f &&
            guides.normal_[5].r_ == -0.5f && guides.normal_[5].b_ == 0.5f &&
            guides.normal_[0].r_ == 0 && guides.albedo_[0].g_ == 0,
        "Guidance did not follow the radiance tile or adaptive scatter indices");
}

/**
 * @brief Verify selectable final denoising quality, sampling metadata and coverage preservation.
 * @param backend Transport backend producing the raw HDR image.
 */
void CheckFinalDenoise(TraceBackend backend) {
    Scene scene;
    scene.background_ = Color{0.12f, 0.2f, 0.3f, 0.4f};
    scene.CreateChild<Mesh>(Geometry::Sphere(0.6f, 24, 12), MeshLambertMaterial{});
    scene.CreateChild<DirectionalLight>()->position_.Set(1, 2, 3);
    const OrthographicCamera camera{-1, 1, 1, -1};
    TraceOptions             options{
                    .size_ = {25, 21},
                      .samples_per_pixel_ = 8, .max_bounces_ = 2, .backend_ = backend
    };
    const auto raw = RenderFixture(scene, camera, options);
    Require(
        raw.device_ && Tracer::SupportsDenoise(*raw.device_),
        "OIDN did not enumerate the selected integration adapter");
    options.denoise_        = true;
    options.denoise_guides_ = false;
    for (auto quality :
         {TraceDenoiseQuality::HIGH, TraceDenoiseQuality::BALANCED, TraceDenoiseQuality::FAST}) {
        options.denoise_quality_ = quality;
        const auto final         = RenderFixture(scene, camera, options);
        const auto unsupported =
            quality == TraceDenoiseQuality::FAST &&
            final.denoise_error_ == "Fast denoising requires Open Image Denoise 2.3 or newer";
        Require(final.denoised_ || unsupported, final.denoise_error_);
        Require(
            unsupported || (!final.denoise_guides_ && !final.denoise_device_.empty() &&
                            final.gpu_denoise_ == raw.gpu_integration_ && final.denoise_ms_ > 0),
            "Color-only denoising used an unexpected adapter or unrequested guides");
        Require(
            final.sampling_.paths_ == raw.sampling_.paths_ &&
                final.gpu_integration_ == raw.gpu_integration_,
            "Final filtering changed transport or sampling counts");
        for (std::size_t i = 0; i < raw.linear_pixels_.size(); ++i) {
            Require(
                final.linear_pixels_[i].a_ == raw.linear_pixels_[i].a_,
                "Final filtering changed straight-alpha coverage");
        }
    }

    /*
     * Use an odd image extent and uneven batches. Compare against a dense
     * dispatch so stale tile offsets or a reused color-only binding are visible.
     */
    options.denoise_quality_ = TraceDenoiseQuality::HIGH;
    options.denoise_guides_  = true;
    const auto guided        = RenderFixture(scene, camera, options);
    options.tile_size_       = {11, 8};
    options.gpu_batch_size_  = 160;
    const auto tiled         = RenderFixture(scene, camera, options);
    for (const auto* result : {&guided, &tiled}) {
        Require(result->denoised_, result->denoise_error_);
        Require(
            result->denoise_guides_ && result->gpu_denoise_ == raw.gpu_integration_ &&
                result->backend_ == raw.backend_ && !result->denoise_device_.empty() &&
                result->sampling_.paths_ == raw.sampling_.paths_,
            "Guided OIDN changed devices or retraced samples");
    }
    for (std::size_t i = 0; i < raw.linear_pixels_.size(); ++i) {
        const auto& a = guided.linear_pixels_[i];
        const auto& b = tiled.linear_pixels_[i];
        Require(
            a.a_ == raw.linear_pixels_[i].a_ && b.a_ == a.a_ &&
                std::max({std::abs(a.r_ - b.r_), std::abs(a.g_ - b.g_), std::abs(a.b_ - b.b_)}) <
                    0.003f,
            "Guided OIDN lost alpha or changed with tile boundaries");
    }
}

/**
 * @brief Verify direct emitter sampling with no analytic lights, environment, or secondary rays.
 */
void CheckMeshEmitter(TraceBackend backend) {
    Scene               scene;
    MeshLambertMaterial matte;
    matte.color_ = {0.8f, 0.8f, 0.8f, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(3, 3), matte);
    MeshStandardMaterial emissive;
    emissive.emissive_           = {1, 0.1f, 0.05f, 1};
    emissive.emissive_intensity_ = 25;
    emissive.side_               = MaterialSide::DOUBLE;
    auto light                   = scene.CreateChild<Mesh>(Geometry::Plane(0.7f, 0.7f), emissive);
    light->position_.Set(1, 0.3f, 1.2f);
    PerspectiveCamera camera;
    const auto        result = RenderFixture(
        scene,
        camera,
        TraceOptions{
                   .size_              = {16, 16},
                   .samples_per_pixel_ = 16,
                   .max_bounces_       = 0,
                   .backend_           = backend
    });
    Require(result.gpu_integration_ == (backend != TraceBackend::CPU),
            "Mesh emitter left the selected integrator");
    const auto pixel = result.linear_pixels_[8 * 16 + 8];
    Require(
        pixel.r_ > 0.08f && pixel.r_ > 4 * pixel.g_ && pixel.g_ > 0,
        "Mesh emitter does not light the diffuse receiver at zero secondary bounces");
}

/**
 * @brief Verify a colored diffuse secondary bounce with no direct light on the receiver.
 * @param backend Device used for nearest-hit queries.
 */
void CheckIndirectBounce(TraceBackend backend = TraceBackend::CPU) {
    Scene               scene;
    MeshLambertMaterial matte;
    matte.color_ = {0.8f, 0.8f, 0.8f, 1};
    scene.CreateChild<Mesh>(Geometry::Plane(3, 3), matte);
    matte.color_ = {0.9f, 0.05f, 0.02f, 1};
    auto wall    = scene.CreateChild<Mesh>(Geometry::Plane(1.6f, 2), matte);
    wall->position_.Set(0.8f, 0, 0.8f);
    wall->rotation_.Set(0, -std::numbers::pi_v<float> / 2, 0);
    auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 5);
    light->position_.Set(-1, 0, 0);

    OrthographicCamera camera{-0.015f, 0.015f, 0.015f, -0.015f};
    TraceOptions       options{
              .size_ = {1, 1},
                .samples_per_pixel_ = 4096, .max_bounces_ = 0, .backend_ = backend
    };
    const auto direct    = RenderFixture(scene, camera, options).linear_pixels_.front();
    options.max_bounces_ = 1;
    const auto indirect  = RenderFixture(scene, camera, options).linear_pixels_.front();
    Require(direct.r_ < 1e-6f && direct.a_ == 1, "Receiver has direct illumination");
    Require(
        indirect.r_ > 0.1f && indirect.r_ > 8 * indirect.g_ && indirect.g_ > 0,
        "Secondary diffuse transport did not carry red radiance from the wall");
}

/**
 * @brief Verify the fixed Lambert policy and both Nerion Toon ramps in a rendered result.
 */
void CheckDiffuseMaterialResponse() {
    const auto render = [](const MeshMaterial& material) {
        Scene scene;
        scene.CreateChild<Mesh>(Geometry::Plane(2, 2), material);
        auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 1);
        light->position_.Set(std::sqrt(1 - 0.25f * 0.25f), 0, 0.25f);
        OrthographicCamera camera{-0.01f, 0.01f, 0.01f, -0.01f};
        const TraceOptions options{
            .size_              = {1, 1},
            .samples_per_pixel_ = 1,
            .max_bounces_       = 0,
            .backend_           = TraceBackend::CPU
        };
        return RenderFixture(scene, camera, options).linear_pixels_.front().r_;
    };
    MeshLambertMaterial lambert;
    lambert.color_ = {1, 1, 1, 1};
    MeshToonMaterial toon;
    toon.color_           = lambert.color_;
    const auto diffuse    = render(lambert);
    const auto bands      = render(toon);
    toon.gradient_map_    = std::make_shared<Texture>(Image{
           {1, 1},
           {51, 0, 0, 255}
    });
    const auto     custom = render(toon);
    constexpr auto kPi    = std::numbers::pi_v<float>;
    Require(std::abs(diffuse * kPi - 0.25f) < 1e-5f, "Lambert response is not cosine weighted");
    Require(
        std::abs(bands * kPi - 0.7f) < 1e-5f && std::abs(custom * kPi - 0.2f) < 1e-5f,
        "The Toon material ignored its built-in or authored direct-light ramp");
}

/**
 * @brief Verify that combined device submissions preserve sample order and the resulting image.
 */
void CheckCombinedQueries() {
    using namespace Detail;
    Scene scene;
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), MeshLambertMaterial{});
    auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3);
    light->position_.Set(0, 0, 1);
    OrthographicCamera camera;
    const TraceOptions options{
        .size_              = {3, 3},
        .samples_per_pixel_ = 8,
        .max_bounces_       = 1,
        .cpu_threads_       = 1,
        .gpu_batch_size_    = 256
    };
    TraceStopSource stop;
    auto            capture = CaptureTraceScene(scene, camera, options);
    PrepareTraceGeometry(capture, stop.get_token());
    const auto bvh    = BuildTraceBvh(capture.primitives_, stop.get_token());
    const auto render = [&](bool cpu, unsigned& dispatches) {
        const auto query = [&](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
            ++dispatches;
            Require(rays.size() <= options.gpu_batch_size_, "Trace dispatch exceeded its limit");
            for (std::size_t index = 0; index < rays.size(); ++index) {
                hits[index] = TraceClosest(bvh, capture.primitives_, rays[index]);
            }
        };
        TraceIntegrator integrator{capture, options, query, cpu, false, stop.get_token()};
        integrator.RenderPass(0, options.samples_per_pixel_, stop.get_token());
        return integrator.Finish(stop.get_token());
    };
    unsigned   hostQueries{}, deviceQueries{};
    const auto host      = render(true, hostQueries);
    const auto device    = render(false, deviceQueries);
    const auto samePixel = [](Color a, Color b) {
        return a.r_ == b.r_ && a.g_ == b.g_ && a.b_ == b.b_ && a.a_ == b.a_;
    };
    Require(hostQueries == 3 && deviceQueries == 2, "Shadow and bounce did not share a dispatch");
    Require(
        std::ranges::equal(host, device, samePixel),
        "Combining device queries changed the integrated image");
}

/**
 * @brief Check rectangular cooperative tiles, bounded CPU slices and pixel coverage.
 */
void CheckCooperativeTiling() {
    using namespace Detail;
    Scene scene;
    scene.background_ = Color{0.1f, 0.2f, 0.3f, 0.75f};
    OrthographicCamera camera;
    const auto         validate = [&](PixelSize size, PixelSize tile, bool cpu) {
        const TraceOptions options{
                    .size_              = size,
                    .samples_per_pixel_ = 4,
                    .max_bounces_       = 0,
                    .gpu_batch_size_    = 2048,
                    .tile_size_         = tile};
        const auto               capture = CaptureTraceScene(scene, camera, options);
        std::vector<std::size_t> dispatches;
        const auto query = [&](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
            dispatches.push_back(rays.size());
            std::ranges::fill(hits, TraceHit{});
        };
        TraceStopSource stop;
        TraceIntegrator integrator{capture, options, query, cpu, false, stop.get_token()};
        TraceTileCursor cursor;
        const auto      count = static_cast<std::size_t>(size.width_) * size.height_;
        bool            complete{};
        for (std::size_t step = 0; step < count && !complete; ++step) {
            complete = integrator.RenderCooperativeTile(cursor, 0, 4, stop.get_token());
        }
        Require(complete, "Cooperative tiling never reached the end of the frame");
        const auto result = integrator.Finish(stop.get_token());
        Require(
            result.size() == count && std::ranges::all_of(
                                          result,
                                          [](Color pixel) {
                                              return pixel.a_ == 0.75f &&
                                                     std::abs(pixel.b_ - 0.3f) < 1e-6f;
                                          }),
            "Cooperative tiles missed or resampled a pixel");
        return dispatches;
    };
    const auto device = validate({31, 19}, {13, 9}, false);
    Require(
        device == std::vector<std::size_t>{468, 468, 180, 468, 468, 180, 52, 52, 20},
        "Cooperative device batches did not retain both tile dimensions");
    const auto host = validate({83, 41}, {47, 17}, true);
    Require(
        std::ranges::all_of(host, [](std::size_t count) { return count <= 128; }),
        "A large configured CPU tile bypassed the cooperative work limit");
}

/**
 * @brief Verify matching rough-glass sampling, total internal reflection, and thin-sheet behavior.
 */
void CheckDielectricSampling() {
    using Detail::EvaluateTraceScattering;
    using Detail::SampleTraceDielectric;
    Detail::TraceSurface surface{
        .normal_       = {0, 0, 1},
        .geometric_    = {0, 0, 1},
        .roughness_    = 0.55f,
        .transmission_ = 1,
        .front_        = true
    };
    const auto view  = glm::normalize(glm::vec3{0.1f, 0.2f, 1});
    const auto rough = SampleTraceDielectric(surface, view, {0.95f, 0.2f, 0.65f});
    float      pdf{};
    const auto response = EvaluateTraceScattering(surface, view, rough.direction_, pdf);
    Require(
        rough.direction_.z < 0 && !rough.delta_ && pdf > 0 && response.r > 0 &&
            std::isfinite(response.r / pdf),
        "Rough refraction did not match its continuous sampling density");
    surface.roughness_ = 0.015f;
    const auto clear   = SampleTraceDielectric(surface, view, {0.95f, 0.2f, 0.65f});
    Require(
        clear.delta_ && glm::length(clear.direction_ - rough.direction_) > 0.04f,
        "Rough transmission did not spread outside the smooth refraction direction");
    surface.color_     = {0.25f, 0.64f, 1};
    const auto enter   = SampleTraceDielectric(surface, view, {0.95f, 0.2f, 0.65f});
    surface.front_     = false;
    const auto leave   = SampleTraceDielectric(surface, -enter.direction_, {0.95f, 0.2f, 0.65f});
    Require(
        std::abs(enter.weight_.r / enter.weight_.b - 0.5f) < 1e-5f &&
            glm::length(enter.weight_ * leave.weight_ - surface.color_) < 1e-5f,
        "A closed glass volume must apply its tint across both interfaces");
    surface.color_     = glm::vec3{1};
    const auto grazing = glm::normalize(glm::vec3{0.9f, 0, 0.3f});
    const auto tir     = SampleTraceDielectric(surface, grazing, {0.95f, 0.2f, 0.65f});
    Require(
        tir.delta_ && tir.direction_.z > 0 && tir.weight_.r == 1,
        "Total internal reflection leaked");
    surface.thin_walled_ = true;
    const auto thin      = SampleTraceDielectric(surface, view, {0.95f, 0.2f, 0.65f});
    Require(
        thin.delta_ && glm::length(thin.direction_ + view) < 1e-6f && thin.weight_.r == 1,
        "A smooth thin sheet bent the exiting ray or lost radiance on a fictitious boundary");
}

/**
 * @brief Verify rough blur and wavelength-dependent absorption through a closed slab.
 * @param backend Device used for nearest-hit queries.
 */
void CheckGlassTransport(TraceBackend backend = TraceBackend::CPU) {
    constexpr float kThickness = 0.4f;
    const auto      render     = [backend](float roughness, Color attenuation) {
        Scene                scene;
        MeshStandardMaterial glass;
        glass.color_                = {1, 1, 1, 1};
        glass.roughness_            = roughness;
        glass.transmission_         = 1;
        glass.thickness_            = kThickness;
        glass.attenuation_distance_ = kThickness;
        glass.attenuation_color_    = attenuation;
        auto slab = scene.CreateChild<Mesh>(Geometry::Box(4, 4, kThickness), glass);
        slab->position_.Set(0, 0, 0.8f);
        scene.CreateChild<Mesh>(
            Geometry::Plane(0.35f, 4),
            MeshBasicMaterial{
                         {1, 1, 1, 1}
        });
        OrthographicCamera camera{-0.015f, 0.015f, 0.015f, -0.015f};
        const TraceOptions options{
                     .size_                    = {1, 1},
                     .samples_per_pixel_       = 4096,
                     .max_bounces_             = 2,
                     .backend_                 = backend,
                     .require_gpu_integration_ = backend == TraceBackend::METAL_RAY_TRACING ||
                                        backend == TraceBackend::METAL_COMPUTE ||
                                        backend == TraceBackend::VULKAN_RAY_TRACING ||
                                        backend == TraceBackend::VULKAN_COMPUTE ||
                                        backend == TraceBackend::DIRECTX_COMPUTE ||
                                        backend == TraceBackend::D3D12_COMPUTE ||
                                        backend == TraceBackend::CUDA
        };
        return RenderFixture(scene, camera, options).linear_pixels_.front();
    };
    const auto clear  = render(0, {1, 1, 1, 1});
    const auto rough  = render(0.68f, {1, 1, 1, 1});
    const auto tinted = render(0, {0.25f, 0.64f, 1, 1});
    Require(clear.r_ > 0.85f && clear.a_ == 1, "The two clear interfaces lost too much light");
    Require(
        rough.r_ > 0.05f && rough.r_ < clear.r_ * 0.75f && rough.a_ == 1,
        "A rough slab did not blur the strip behind it");
    Require(
        std::abs(tinted.r_ / tinted.b_ - 0.25f) < 0.01f &&
            std::abs(tinted.g_ / tinted.b_ - 0.64f) < 0.01f,
        "Beer-Lambert attenuation did not match the traveled slab thickness");
}

/**
 * @brief Verify that a rough white conductor in a uniform white environment returns unit radiance.
 * @param backend Integrator used for the white furnace test.
 */
void CheckMetalEnergy(TraceBackend backend) {
    Scene scene;
    scene.environment_ = Environment::FromEquirectangular({1, 1}, std::array{1.f, 1.f, 1.f});
    MeshStandardMaterial metal;
    metal.color_     = {1, 1, 1, 1};
    metal.metalness_ = 1;
    metal.roughness_ = 0.8f;
    scene.CreateChild<Mesh>(Geometry::Plane(4, 4), metal);
    const OrthographicCamera camera{-0.1f, 0.1f, 0.1f, -0.1f};
    const TraceOptions       options{
              .size_                    = {2, 2},
              .samples_per_pixel_       = 2048,
              .max_bounces_             = 1,
              .backend_                 = backend,
              .require_gpu_integration_ = backend != TraceBackend::CPU
    };
    const auto result = RenderFixture(scene, camera, options);
    for (const auto& pixel : result.linear_pixels_) {
        Require(
            std::abs(pixel.r_ - 1) < 0.035f && pixel.r_ == pixel.g_ && pixel.g_ == pixel.b_,
            "Rough white metal did not conserve energy in the white furnace");
    }
}

/**
 * @brief A tiny diffuse receiver sees the underside of a smooth, off-axis metal reflector.
 * @param backend Device integrator to use for the indirect highlight.
 */
void CheckGlossyFilter(TraceBackend backend) {
    Scene scene;
    scene.CreateChild<Mesh>(Geometry::Plane(0.2f, 0.2f), MeshLambertMaterial{});
    MeshStandardMaterial metal;
    metal.color_     = {1, 1, 1, 1};
    metal.metalness_ = 1;
    metal.roughness_ = 0.02f;
    metal.side_      = MaterialSide::DOUBLE;
    auto reflector   = scene.CreateChild<Mesh>(Geometry::Plane(0.8f, 0.8f), metal);
    reflector->position_.Set(1.1f, 0, 1);
    auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 4);
    sun->position_.Set(0, 0, -1);
    const OrthographicCamera camera{-0.01f, 0.01f, 0.01f, -0.01f};
    TraceOptions             options{
                    .size_                    = {1, 1},
                    .samples_per_pixel_       = 4096,
                    .max_bounces_             = 1,
                    .backend_                 = backend,
                    .require_gpu_integration_ = backend != TraceBackend::CPU
    };
    const auto filtered    = RenderFixture(scene, camera, options).linear_pixels_.front();
    options.filter_glossy_ = 0;
    const auto raw         = RenderFixture(scene, camera, options).linear_pixels_.front();
    Require(
        filtered.r_ > 0.002f && raw.r_ < 0.0001f,
        "Indirect glossy filtering failed to broaden the highlight after a diffuse bounce");
    reflector->position_.Set(0, 0, 1);
    sun->position_.Set(0.2f, 0, 1);
    options.max_bounces_   = 0;
    const auto direct      = RenderFixture(scene, camera, options).linear_pixels_.front();
    options.filter_glossy_ = 1;
    const auto primary     = RenderFixture(scene, camera, options).linear_pixels_.front();
    Require(
        direct.r_ > 0 && direct.r_ == primary.r_,
        "Glossy filtering changed directly visible light");
}

/**
 * @brief Verify bright emissive radiance through clear and absorbing closed glass.
 */
void CheckEmissionThroughGlass() {
    Scene                scene;
    MeshStandardMaterial emitter;
    emitter.color_              = {0, 0, 0, 1};
    emitter.emissive_           = {1, 1, 1, 1};
    emitter.emissive_intensity_ = 9;
    scene.CreateChild<Mesh>(Geometry::Plane(5, 5), emitter);
    const OrthographicCamera camera{-0.03f, 0.03f, 0.03f, -0.03f};
    const TraceOptions       options{
              .size_              = {3, 3},
              .samples_per_pixel_ = 512,
              .max_bounces_       = 4,
              .backend_           = TraceBackend::CPU
    };
    const auto           direct = RenderFixture(scene, camera, options).linear_pixels_[4];
    MeshStandardMaterial glass;
    glass.transmission_         = 1;
    glass.roughness_            = 0;
    glass.thickness_            = 0.4f;
    glass.attenuation_distance_ = 0.4f;
    glass.attenuation_color_    = {0.33f, 0.68f, 0.95f, 1};
    scene.CreateChild<Mesh>(Geometry::Box(4, 4, 0.4f), glass)->position_.Set(0, 0, 1);
    const auto through = RenderFixture(scene, camera, options).linear_pixels_[4];
    Require(
        direct.r_ == 9 && through.b_ > 6 && through.b_ < direct.b_ && through.g_ > through.r_ &&
            through.b_ > through.g_ && through.a_ == 1,
        "Emissive light through thick glass lost HDR energy or its absorption tint");
}

/**
 * @brief Exercise the same work controller used by every device path backend.
 */
void CheckAdaptiveTraceWork() {
    using namespace std::chrono_literals;
    using namespace Detail;
    TraceOptions options;
    options.gpu_batch_size_ = 131072;
    TraceGpuWork work{options};
    const auto   initial = work.Pixels(4);
    work.Observe(initial * 4, 1ms);
    const auto fast = work.Pixels(4);
    Require(fast > initial && fast * 4 <= options.gpu_batch_size_, "GPU budget did not grow");
    Require(
        work.Pixels(1) <= 65536 && work.Samples(work.Pixels(1), 8) > 1,
        "Timed GPU growth enlarged readback storage instead of batching samples");
    work.Observe(fast * 4, 64ms);
    const auto slow = work.Pixels(4);
    Require(
        slow > 0 && slow * work.Samples(slow, 4) < initial * 4,
        "Expensive GPU work did not shrink the budget");
    Require(
        work.Pixels(64) == work.Pixels(1), "A slow device lost parallel pixels to serial samples");
    work.Observe(1, 1ms);
    Require(work.Pixels(4) == slow, "A tiny edge tile increased the next tile budget");
    Require(work.Samples(slow, 1) == 1, "Dispatch exceeded the end sample index");

    options.gpu_batch_size_ = 1;
    TraceGpuWork    tiny{options};
    TraceStopSource stop;
    unsigned        calls{};
    RunTraceGpuBatches(tiny, 1, 0, 16, stop.get_token(), [&](unsigned first, unsigned count) {
        Require(first == 0 && count == 1, "A GPU dispatch exceeded the hard path limit");
        ++calls;
        stop.request_stop();
    });
    Require(calls == 1, "GPU dispatch continued after cancellation");

    options.gpu_batch_size_         = 256;
    options.gpu_dispatch_target_ms_ = 0;
    TraceGpuWork fixed{options};
    fixed.Observe(256, 64ms);
    Require(fixed.Pixels(4) == 64, "Disabled adaptation changed the hard path budget");

    options.max_bounces_            = 1024;
    options.gpu_dispatch_target_ms_ = 1;
    TraceGpuWork deep{options};
    deep.Observe(deep.Pixels(1), 30ms);
    Require(deep.Pixels(1) >= 1, "The deep-path budget underflowed");
}

/**
 * @brief Merge sparse vertical strips even when the bottom and right edge tiles are cropped.
 */
void CheckAdaptiveStrips() {
    using namespace Detail;
    const TraceOptions options{
        .size_                  = {65, 49},
        .samples_per_pixel_     = 6,
        .noise_threshold_       = 0.001f,
        .min_samples_per_pixel_ = 4,
        .adaptive_batch_spp_    = 1
    };
    const auto      capture = CaptureTraceScene(Scene{}, OrthographicCamera{}, options);
    TraceStopSource stop;
    unsigned        submissions{};
    const auto      renderer = [&](std::size_t      origin,
                              PixelSize        extent,
                              unsigned         first,
                              unsigned         end,
                              std::span<Color> pixels,
                              TraceGpuWork&,
                              TraceStopToken) {
        if (first == 5) {
            ++submissions;
            Require(
                extent.height_ == 49 && ((origin == 16 && extent.width_ == 16) ||
                                         (origin == 48 && extent.width_ == 17)),
                "The last pass touched a converged tile");
        }
        for (int y = 0; y < extent.height_; ++y) {
            for (int x = 0; x < extent.width_; ++x) {
                const auto index  = origin + y * 65 + x;
                const auto column = index % 65;
                const bool noisy  = (column >= 16 && column < 32) || column >= 48;
                auto&      pixel  = pixels[index];
                pixel.r_ += noisy ? float(first % 2) : 1.f;
                pixel.a_ += float(end - first);
            }
        }
    };
    TraceIntegrator integrator{capture, options, {}, false, false, stop.get_token(), renderer};
    for (unsigned first = 0; first < 6; ++first) {
        integrator.RenderPass(first, first + 1, stop.get_token());
    }
    const auto stats = integrator.Sampling(6);
    Require(
        submissions == 2 && stats.paths_ == (32 * 5 + 33 * 6) * 49 &&
            stats.converged_pixels_ == 32 * 49,
        "Sparse adaptive strips repeated or lost samples");
    const auto result = integrator.Finish(stop.get_token());
    Require(
        result.front().r_ == 1 && result.back().r_ == 0.5f && result.back().a_ == 1,
        "A cropped strip did not retain the requested samples");
}

/**
 * @brief Verify indexed submissions, retries and cancellation after part of the frame retires.
 */
void CheckIndexedTraceWork() {
    using namespace Detail;
    constexpr unsigned kWidth = 19, kHeight = 7;
    TraceOptions       options{
              .size_                   = {kWidth, kHeight},
              .samples_per_pixel_      = 7,
              .gpu_batch_size_         = 32,
              .tile_size_              = {     1,       1},
              .gpu_dispatch_target_ms_ = 0,
              .noise_threshold_        = 0.001f,
              .min_samples_per_pixel_  = 4,
              .adaptive_batch_spp_     = 1
    };
    const auto capture = CaptureTraceScene(Scene{}, OrthographicCamera{}, options);
    for (const bool cancel : {false, true}) {
        TraceStopSource                        stop;
        std::array<unsigned, kWidth * kHeight> counts{};
        unsigned                               dense{}, sparse{}, retries{};
        const auto                             renderer = [&](std::size_t      origin,
                                  PixelSize        extent,
                                  unsigned         first,
                                  unsigned         end,
                                  std::span<Color> sums,
                                  TraceGpuWork&    work,
                                  TraceStopToken) {
            const auto indices = work.PixelIndices();
            const auto count = static_cast<unsigned>(extent.width_ * extent.height_);
            Require(count <= 32 && end == first + 1, "Invalid indexed dispatch range");
            if (first < 5) {
                ++dense;
                Require(indices.empty(), "The dense pass uploaded redundant pixel indices");
            } else {
                ++sparse;
                if (sparse == 1) {
                    Require(indices.size() == 32, "Sparse pixels were not compacted");
                    ++retries;
                    throw TraceException{
                        TraceError::OUT_OF_MEMORY, "Simulated index buffer failure"};
                }
                Require(count <= 16, "A failed sparse dispatch exceeded its retry bound");
                if (cancel) {
                    stop.request_stop();
                    return;
                }
            }
            for (unsigned i = 0; i < count; ++i) {
                const auto pixel = indices.empty() ? origin + i : indices[i];
                Require(
                    pixel < counts.size() && counts[pixel] == first,
                    "Indexed dispatch duplicated or skipped a sample");
                ++counts[pixel];
                sums[pixel].r_ += pixel % 2 ? float(first % 2) : 1.f;
                sums[pixel].a_ += 1;
            }
        };
        TraceIntegrator integrator{
            capture, options, {}, false, false, stop.get_token(), renderer, true};
        for (unsigned sample = 0; sample < 7 && !stop.stop_requested(); ++sample) {
            integrator.RenderPass(sample, sample + 1, stop.get_token());
        }
        Require(dense == 25 && retries == 1, "Incorrect dense batch or sparse retry count");
        if (cancel) {
            Require(sparse == 2, "An indexed submission continued after cancellation");
            continue;
        }
        const auto stats  = integrator.Sampling(7);
        const auto result = integrator.Finish(stop.get_token());
        Require(
            stats.paths_ == 67 * 5 + 66 * 7 && stats.converged_pixels_ == 67,
            "Indexed sample statistics did not match the completed paths");
        for (std::size_t i = 0; i < counts.size(); ++i) {
            Require(
                counts[i] == (i % 2 ? 7 : 5) && result[i].a_ == 1 &&
                    std::abs(result[i].r_ - (i % 2 ? 3.f / 7 : 1.f)) < 1e-6f,
                "Retired pixels were not preserved after a sparse retry");
        }
    }
}

/**
 * @brief Verify retry coverage, accumulated samples and termination on GPU memory failures.
 */
void CheckGpuTileRecovery() {
    using namespace Detail;
    Scene              scene;
    OrthographicCamera camera;
    TraceOptions       options{
              .size_                   = {19, 5},
              .samples_per_pixel_      = 8,
              .gpu_batch_size_         = 256,
              .tile_size_              = { 7, 4},
              .gpu_dispatch_target_ms_ = 0,
              .min_samples_per_pixel_  = 8,
              .adaptive_batch_spp_     = 4
    };
    const auto            capture = CaptureTraceScene(scene, camera, options);
    constexpr std::size_t kPixels = 19 * 5;
    TraceStopSource       stop;
    for (const auto precision : {0.f, 0.02f}) {
        options.noise_threshold_ = precision;
        std::array<unsigned, kPixels> written{};
        std::vector<unsigned>         rejected;
        const auto                    renderer = [&](std::size_t      pixel,
                                  PixelSize        extent,
                                  unsigned         first,
                                  unsigned         end,
                                  std::span<Color> destination,
                                  TraceGpuWork&,
                                  TraceStopToken) {
            const unsigned count = extent.width_ * extent.height_;
            if (pixel == 7 && count > 3) {
                Require(written[0] == 2, "The fixture must fail after a tile has completed");
                const auto code =
                    rejected.empty() ? TraceError::OUT_OF_MEMORY : TraceError::RESOURCE_LIMIT;
                rejected.push_back(count);
                throw TraceException{code, "Simulated GPU tile allocation failure"};
            }
            Require(rejected.empty() || count <= 3, "The job forgot its working slice limit");
            for (int y = 0; y < extent.height_; ++y) {
                const auto row = pixel + static_cast<std::size_t>(y) * options.size_.width_;
                for (int x = 0; x < extent.width_; ++x) {
                    const auto index = row + x;
                    Require(
                        index < written.size() && written[index] == first,
                        "Retry skipped or repeated pixel samples");
                    written[index]     = end;
                    const auto samples = end - first;
                    auto&      sum     = destination[index];
                    sum.r_ += float((index + 1) * samples);
                    sum.g_ += float((first + end - 1) * samples) / 2;
                    sum.a_ += float(samples);
                }
            }
        };
        TraceIntegrator integrator{capture, options, {}, false, false, stop.get_token(), renderer};
        integrator.RenderPass(0, 2, stop.get_token());
        Require(
            rejected == std::vector<unsigned>{28, 14, 7} &&
                integrator.Sampling(2).paths_ == kPixels * 2,
            "GPU allocation retry did not preserve the completed pass");
        integrator.RenderPass(2, 4, stop.get_token());
        integrator.RenderPass(4, 8, stop.get_token());
        Require(integrator.Sampling(8).paths_ == kPixels * 8, "Retry changed the path count");
        const auto result = integrator.Finish(stop.get_token());
        Require(result.size() == kPixels, "Retried GPU render did not finish");
        for (std::size_t index = 0; index < result.size(); ++index) {
            const auto pixel = result[index];
            Require(
                pixel.r_ == float(index + 1) && pixel.g_ == 3.5f && pixel.a_ == 1,
                "Changing the slice size changed the integrated frame");
        }
    }

    options.noise_threshold_ = 0;
    for (const bool cancel : {false, true}) {
        TraceStopSource terminal;
        unsigned        attempts{};
        const auto      renderer = [&](std::size_t,
                                  PixelSize extent,
                                  unsigned,
                                  unsigned,
                                  std::span<Color>,
                                  TraceGpuWork&,
                                  TraceStopToken) {
            constexpr std::array kSliceSizes{28, 14, 7, 3, 1};
            Require(
                attempts < kSliceSizes.size() &&
                    extent.width_ * extent.height_ == kSliceSizes[attempts],
                "Persistent GPU failure did not reach the minimum slice");
            ++attempts;
            if (cancel) {
                terminal.request_stop();
            }
            throw TraceException{TraceError::OUT_OF_MEMORY, "Simulated persistent GPU failure"};
        };
        TraceIntegrator integrator{
            capture, options, {}, false, false, terminal.get_token(), renderer};
        bool failed{};
        try {
            integrator.RenderPass(0, 2, terminal.get_token());
        } catch (const TraceException& failure) {
            failed = failure.code_ == TraceError::OUT_OF_MEMORY;
        }
        Require(
            (cancel && !failed && attempts == 1) || (!cancel && failed && attempts == 5),
            "GPU recovery ignored cancellation or lost its terminal error");
    }
}

/**
 * @brief Exercise shared RGBA8 textures, signed wrap seams, alpha and tangent reconstruction.
 * @param backend Explicit device backend under test.
 */
void CheckMappedSurface(TraceBackend backend) {
    for (const bool linear : {false, true}) {
        TextureSampling sampler;
        sampler.wrap_u_ = TextureSampling::Wrap::REPEAT;
        sampler.wrap_v_ = TextureSampling::Wrap::MIRRORED_REPEAT;
        sampler.magnification_ =
            linear ? TextureSampling::Filter::LINEAR : TextureSampling::Filter::NEAREST;
        const auto color = Texture::WithCoordinates(
            std::make_shared<Texture>(
                Image{
                    {3, 1},
                    {255, 32, 128, 255, 128, 160, 255, 0, 32, 255, 64, 255}
        },
                TextureColorSpace::SRGB,
                sampler),
            TextureCoordinates{
                .offset_ = {-0.71f, -1.2f}, .scale_ = {2.6f, 2.7f}, .rotation_ = 0.17f});
        MeshPhongMaterial material;
        material.map_        = color;
        material.normal_map_ = std::make_shared<Texture>(
            Image{
                {2, 2},
                {192, 96, 245, 255, 116, 209, 192, 255, 154, 127, 225, 255, 62, 146, 210, 255}
        },
            TextureColorSpace::LINEAR,
            sampler);

        /*
         * The normal map takes priority over the height map on every adapter, including
         * those that cannot evaluate a standalone height field.
         */
        material.bump_map_     = color;
        material.specular_map_ = color;
        material.specular_     = {0.25f, 0.15f, 0.3f, 1};
        material.alpha_test_   = 0.36f;
        Scene      scene;
        const auto plane = Geometry::Plane(1, 2);
        scene.CreateChild<Mesh>(plane, material)->position_.Set(-0.5f, 0, 0);
        scene.CreateChild<Mesh>(plane, material)->position_.Set(0.5f, 0, 0);
        auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3);
        light->position_.Set(0.25f, 0.3f, 1);
        OrthographicCamera camera{-0.97f, 0.97f, 0.97f, -0.97f};
        TraceOptions       options{
                  .size_              = {32, 19},
                  .samples_per_pixel_ = 4,
                  .max_bounces_       = 0,
                  .backend_           = TraceBackend::CPU
        };
        const auto cpu   = RenderFixture(scene, camera, options);
        options.backend_ = backend;
        const auto gpu   = RenderFixture(scene, camera, options);
        Require(gpu.gpu_integration_ && gpu.backend_ == backend, "Mapped surface changed backend");
        double error{}, energy{};
        for (std::size_t i = 0; i < cpu.linear_pixels_.size(); ++i) {
            const auto a = cpu.linear_pixels_[i];
            const auto b = gpu.linear_pixels_[i];
            energy += a.r_ + a.g_ + a.b_;
            error += std::abs(a.r_ - b.r_) + std::abs(a.g_ - b.g_) + std::abs(a.b_ - b.b_) +
                     std::abs(a.a_ - b.a_);
        }
        Require(
            energy > 1 && error < 0.003 * cpu.linear_pixels_.size(),
            "Device texture color, alpha or mapped lighting differs from CPU");
    }
}

/**
 * @brief Compare the extended GPU surface lobes against CPU transport and coverage.
 * @param backend Explicit device backend, including adapters without these features.
 */
void CheckExtendedSurfaces(TraceBackend backend) {
    /*
     * Include a uniform sky for the sampled lobe and an oblique sun for direct evaluation.
     * The backing plane gives transmitted rays a finite, nonzero absorption distance.
     */
    const OrthographicCamera camera{-0.95f, 0.95f, 0.95f, -0.95f};
    const auto               plane = Geometry::Plane(2, 2);
    Scene                    scene;
    scene.environment_ = Environment::FromEquirectangular({1, 1}, std::array{0.2f, 0.3f, 0.4f});
    scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3)->position_.Set(0.42f, 0.23f, 1);
    scene.CreateChild<Mesh>(Geometry::Plane(6, 6), MeshBasicMaterial{})->position_.Set(0, 0, -0.6f);
    const auto mesh  = scene.CreateChild<Mesh>(plane, MeshStandardMaterial{});
    const auto check = [&](const MeshStandardMaterial& material, std::string_view message) {
        mesh->SetMaterial(material);
        TraceOptions options{
            .size_                    = {19, 13},
            .samples_per_pixel_       = 32,
            .max_bounces_             = 1,
            .backend_                 = backend,
            .require_gpu_integration_ = true
        };

        const auto gpu                   = RenderFixture(scene, camera, options);
        options.backend_                 = TraceBackend::CPU;
        options.require_gpu_integration_ = false;
        const auto cpu                   = RenderFixture(scene, camera, options);
        Require(
            gpu.gpu_integration_ && gpu.backend_ == backend &&
                gpu.linear_pixels_.size() == cpu.linear_pixels_.size(),
            "Extended surface did not finish on the selected GPU");

        /*
         * Compare linear channels before display encoding. The plane covers the entire frame.
         */
        double error{}, energy{};
        for (std::size_t i = 0; i < cpu.linear_pixels_.size(); ++i) {
            const auto a = cpu.linear_pixels_[i];
            const auto b = gpu.linear_pixels_[i];
            Require(a.a_ == 1 && b.a_ == 1, "Extended surface lost camera coverage");
            energy += a.r_ + a.g_ + a.b_;
            error += std::abs(a.r_ - b.r_) + std::abs(a.g_ - b.g_) + std::abs(a.b_ - b.b_);
        }
        Require(energy > 1 && error < 0.003 * cpu.linear_pixels_.size(), message);
    };

    /*
     * Rotate the brushed axis away from the fallback tangent, then provide authored tangents.
     */
    MeshStandardMaterial brushed;
    brushed.color_               = {0.65f, 0.32f, 0.15f, 1};
    brushed.metalness_           = 1;
    brushed.roughness_           = 0.47f;
    brushed.anisotropy_          = 0.74f;
    brushed.anisotropy_rotation_ = 0.46f;
    check(brushed, "Rotated anisotropic GGX differs from CPU");
    plane->ComputeTangents();
    check(brushed, "Authored anisotropic tangents differ from CPU");

    /*
     * A rotated, non-square height map distinguishes pre-transform texel steps from offsets
     * in filtered texture space. Distinct green and blue bytes expose incorrect channel reads.
     */
    MeshStandardMaterial clay;
    clay.color_             = {0.62f, 0.22f, 0.08f, 1};
    clay.roughness_         = 0.58f;
    clay.diffuse_roughness_ = 0.72f;
    check(clay, "Rough diffuse energy differs from CPU");
    Image height;
    height.size_   = {3, 2};
    height.pixels_ = {24,  0, 128, 255, 210, 0, 128, 255, 76,  0, 128, 255,
                      180, 0, 128, 255, 54,  0, 128, 255, 255, 0, 128, 255};
    TextureSampling sampler;
    sampler.wrap_u_ = sampler.wrap_v_ = TextureSampling::Wrap::REPEAT;
    TextureCoordinates uv;
    uv.offset_     = {-0.21f, 0.08f};
    uv.scale_      = {1.7f, 2.4f};
    uv.rotation_   = 0.37f;
    clay.bump_map_ = Texture::WithCoordinates(
        std::make_shared<Texture>(std::move(height), TextureColorSpace::LINEAR, sampler), uv);
    clay.bump_scale_        = 0.83f;
    clay.diffuse_roughness_ = 0;
    check(clay, "Height gradient or UV transform differs from CPU");

    /*
     * Without authored tangents, use the UV derivatives when available. A mesh without UVs
     * must retain its smooth normal even if a grain texture is bound to the material.
     */
    const auto unwrapped = Geometry::Plane(2, 2);
    mesh->SetGeometry(unwrapped);
    clay.diffuse_roughness_ = 0.72f;
    check(clay, "Rough clay with reconstructed tangents differs from CPU");
    for (auto& vertex : unwrapped->EditVertices()) {
        vertex.uv_ = {};
    }
    unwrapped->MarkNeedsUpdate();
    check(clay, "Degenerate UVs produced a spurious bump normal");
    mesh->SetGeometry(plane);
    clay.clearcoat_           = 0.62f;
    clay.clearcoat_roughness_ = 0.32f;
    check(clay, "Height-mapped substrate perturbed the clearcoat normal");

    /*
     * Keep optical absorption independent of the outer coat's strength and roughness.
     */
    MeshStandardMaterial resin;
    resin.color_                = {0.92f, 0.83f, 0.65f, 1};
    resin.roughness_            = 0.31f;
    resin.clearcoat_            = 0.83f;
    resin.clearcoat_roughness_  = 0.38f;
    resin.transmission_         = 0.54f;
    resin.thickness_            = 1;
    resin.attenuation_color_    = {0.12f, 0.48f, 0.86f, 1};
    resin.attenuation_distance_ = 0.6f;
    check(resin, "Clearcoat with absorbing transmission differs from CPU");

    /*
     * Read the same packed image through two different UV channels. The oblique secondary
     * UVs and independent transforms make an incorrect descriptor or channel visible.
     * Ambient irradiance isolates the contribution of the occlusion mask.
     */
    scene.CreateChild<AmbientLight>(Color{1, 0.8f, 0.6f, 1}, 1.5f);
    plane->SetUVs(
        std::array{
            Vec2{1,    0},
            Vec2{0, 0.2f},
            Vec2{0,    1},
            Vec2{1, 0.8f}
    },
        1);
    Image masks;
    masks.size_   = {3, 2};
    masks.pixels_ = {33,  201, 144, 255, 239, 125, 201, 255, 69,  184, 248, 255,
                     177, 138, 226, 255, 93,  239, 82,  255, 218, 165, 120, 255};
    const auto packed =
        std::make_shared<Texture>(std::move(masks), TextureColorSpace::LINEAR, sampler);
    const auto primary             = Texture::WithCoordinates(packed, uv);
    uv.channel_                    = 1;
    uv.rotation_                   = -0.29f;
    const auto           secondary = Texture::WithCoordinates(packed, uv);
    MeshStandardMaterial masked;
    masked.color_                  = {0.75f, 0.49f, 0.2f, 1};
    masked.metalness_              = 0.64f;
    masked.roughness_              = 0.73f;
    masked.metallic_roughness_map_ = primary;
    masked.ao_map_                 = secondary;
    masked.ao_map_intensity_       = 0.57f;
    check(masked, "Metalness, roughness or ambient occlusion masks differ from CPU");

    brushed.anisotropy_map_ = secondary;
    check(brushed, "Mapped anisotropic angle or strength differs from CPU");
    clay.diffuse_roughness_map_   = secondary;
    clay.clearcoat_map_           = primary;
    clay.clearcoat_roughness_map_ = secondary;
    clay.clearcoat_roughness_     = 0.56f;
    check(clay, "Mapped rough diffuse or coating differs from CPU");

    /*
     * The green thickness channel alternates between a thin sheet and an absorbing
     * volume. Nearest filtering keeps both cases distinct across the frame.
     */
    Image thickness;
    thickness.size_        = {2, 1};
    thickness.pixels_      = {255, 0, 255, 255, 0, 255, 0, 255};
    sampler.magnification_ = TextureSampling::Filter::NEAREST;
    resin.thickness_map_ =
        std::make_shared<Texture>(std::move(thickness), TextureColorSpace::LINEAR, sampler);
    resin.transmission_map_ = secondary;
    check(resin, "Mapped transmission or thin-sheet selection differs from CPU");

    /*
     * All eight masks coexist with a bump map and a color map. Validate the shared
     * tangent stream and ensure the coating and absorption keep independent values.
     */
    masked.map_                     = secondary;
    masked.bump_map_                = clay.bump_map_;
    masked.bump_scale_              = 0.35f;
    masked.anisotropy_              = brushed.anisotropy_;
    masked.anisotropy_rotation_     = brushed.anisotropy_rotation_;
    masked.anisotropy_map_          = brushed.anisotropy_map_;
    masked.diffuse_roughness_       = clay.diffuse_roughness_;
    masked.diffuse_roughness_map_   = clay.diffuse_roughness_map_;
    masked.clearcoat_               = clay.clearcoat_;
    masked.clearcoat_map_           = clay.clearcoat_map_;
    masked.clearcoat_roughness_     = clay.clearcoat_roughness_;
    masked.clearcoat_roughness_map_ = clay.clearcoat_roughness_map_;
    masked.transmission_            = resin.transmission_;
    masked.transmission_map_        = resin.transmission_map_;
    masked.thickness_               = resin.thickness_;
    masked.thickness_map_           = resin.thickness_map_;
    masked.attenuation_color_       = resin.attenuation_color_;
    masked.attenuation_distance_    = resin.attenuation_distance_;
    check(masked, "Combined surface maps differ from CPU");
}

/**
 * @brief Compare shader-integrated paths to the CPU on common untextured materials.
 * @param backend GPU path backend to compare.
 */
void CheckDeviceIntegration(TraceBackend backend) {
    CheckMappedSurface(backend);
    CheckExtendedSurfaces(backend);
    CheckMeshEmitter(backend);
    CheckZeroDistanceCrossing(backend);
    CheckStratifiedCoverage(backend);
    CheckMetalEnergy(backend);
    CheckGlossyFilter(backend);
    CheckNumericalRange(backend);
    CheckDimLighting(backend);
    CheckStratifiedLights(backend);
    CheckRectAreaOrientation(backend);
    CheckPunctualBoundaries(backend);
    CheckLightInventory(backend);
    CheckMaterialInventory(backend);
    CheckEnvironmentInventory(backend);
    CheckAdaptivePrecision(backend);
    if (backend == TraceBackend::METAL_COMPUTE || backend == TraceBackend::METAL_RAY_TRACING) {
        CheckAdaptivePixelOrder(backend);
    }
    const auto support = Tracer::CheckBackend(backend);
    Require(!support.devices_.empty(), support.reason_);
    const auto&                       selected = support.devices_.front();
    std::promise<TraceInitialization> initialization;
    auto                              initialized = initialization.get_future();
    auto                              initialize =
        Tracer::InitializeAsync(backend, selected.index_, [&](TraceInitialization result) {
            initialization.set_value(std::move(result));
        });
    if (initialized.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        initialize.request_stop();
        std::abort();
    }
    const auto ready = initialized.get();
    Require(ready && ready.device_->index_ == selected.index_, ready.error_);
    Scene scene;
    scene.background_ = Color{0.06f, 0.12f, 0.18f, 0.7f};
    MeshStandardMaterial standard;
    standard.color_     = {0.78f, 0.46f, 0.11f, 1};
    standard.roughness_ = 0.36f;
    standard.metalness_ = 0.55f;
    auto sphere         = scene.CreateChild<Mesh>(Geometry::Sphere(0.38f, 32, 16), standard);
    sphere->position_.Set(-0.45f, 0.2f, 0.2f);
    MeshPhongMaterial phong;
    phong.color_ = {0.12f, 0.34f, 0.62f, 1};
    auto gloss   = scene.CreateChild<Mesh>(Geometry::Sphere(0.34f, 28, 14), phong);
    gloss->position_.Set(0.49f, 0.15f, 0.23f);
    MeshLambertMaterial lambert;
    lambert.color_ = {0.70f, 0.55f, 0.49f, 1};
    auto matte     = scene.CreateChild<Mesh>(Geometry::Plane(1.4f, 0.44f), lambert);
    matte->position_.Set(0, -0.46f, 0);
    MeshToonMaterial toon;
    toon.color_ = {0.14f, 0.68f, 0.49f, 1};
    auto ramp   = scene.CreateChild<Mesh>(Geometry::Plane(0.25f, 0.24f), toon);
    ramp->position_.Set(0.48f, -0.37f, 0.08f);
    auto basic = scene.CreateChild<Mesh>(
        Geometry::Plane(0.3f, 0.24f),
        MeshBasicMaterial{
            {0.11f, 0.08f, 0.4f, 1}
    });
    basic->position_.Set(-0.54f, -0.40f, 0.08f);
    auto light = scene.CreateChild<DirectionalLight>(Color{0.9f, 0.96f, 1, 1}, 4);
    light->position_.Set(0.3f, 1, 2);
    OrthographicCamera camera{-1, 1, 0.72f, -0.72f};
    TraceOptions       options{
              .size_              = {49, 37},
              .samples_per_pixel_ = 24,
              .max_bounces_       = 4,
              .backend_           = TraceBackend::CPU,
              .tile_size_         = {13,  9}
    };
    const auto reference = RenderFixture(scene, camera, options);
    options.UseDevice(selected);
    options.require_gpu_integration_ = true;
    const auto result                = RenderFixture(scene, camera, options);
    Require(result.gpu_integration_, "Expected the device path shader");
    float error         = 0;
    float coverageError = 0;
    for (std::size_t index = 0; index < reference.linear_pixels_.size(); ++index) {
        const auto a = reference.linear_pixels_[index];
        const auto b = result.linear_pixels_[index];
        error += std::abs(a.r_ - b.r_) + std::abs(a.g_ - b.g_) + std::abs(a.b_ - b.b_);
        coverageError += std::abs(a.a_ - b.a_);
    }
    const auto pixelCount = static_cast<float>(reference.linear_pixels_.size());
    Require(error / (pixelCount * 3) < 0.004f, "GPU lighting or BSDF differs from the CPU");
    Require(coverageError / pixelCount < 0.001f, "GPU camera or sidedness differs from the CPU");

    auto narrow                    = options;
    narrow.gpu_batch_size_         = 128;
    narrow.gpu_dispatch_target_ms_ = 1;
    narrow.max_bounces_            = 64;
    narrow.samples_per_pixel_      = 3;
    const auto adaptiveCompletion  = std::make_shared<std::promise<TraceResult>>();
    auto       adaptiveReady       = adaptiveCompletion->get_future();
    auto       adaptiveStop =
        Tracer::RenderAsync(scene, camera, narrow, [adaptiveCompletion](TraceResult image) {
            adaptiveCompletion->set_value(std::move(image));
        });
    narrow.gpu_dispatch_target_ms_ = 0;
    const auto fixed               = RenderFixture(scene, camera, narrow);
    if (adaptiveReady.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        adaptiveStop.request_stop();
        throw std::runtime_error("Concurrent adaptive GPU job did not complete");
    }
    const auto adaptive = adaptiveReady.get();
    Require(adaptive.error_.empty(), adaptive.error_);
    Require(adaptive.gpu_integration_ && fixed.gpu_integration_, "GPU scheduling changed backend");
    Require(
        adaptive.linear_pixels_.size() == fixed.linear_pixels_.size(),
        "Concurrent GPU jobs produced different output sizes");
    for (std::size_t index = 0; index < fixed.linear_pixels_.size(); ++index) {
        const auto a = adaptive.linear_pixels_[index];
        const auto b = fixed.linear_pixels_[index];
        Require(
            std::abs(a.r_ - b.r_) < 1e-5f && std::abs(a.g_ - b.g_) < 1e-5f &&
                std::abs(a.b_ - b.b_) < 1e-5f && a.a_ == b.a_,
            "Adaptive slices changed samples or left a hole in an edge tile");
    }
    scene.environment_ = Environment::FromEquirectangular(
        {2, 2},
        std::array{0.34f, 0.59f, 0.8f, 1.1f, 0.22f, 0.13f, 0.09f, 0.21f, 0.61f, 0.72f, 0.4f, 0.2f});
    scene.background_environment_ = scene.environment_;
    scene.SetEnvironmentRotation({0.35f, 0.71f, -0.18f, EulerOrder::YZX});
    scene.SetBackgroundRotation({-0.44f, 0.95f, 0.38f, EulerOrder::ZXY});
    scene.background_blurriness_  = 0.52f;
    auto cpuOptions               = options;
    cpuOptions.backend_           = TraceBackend::CPU;
    cpuOptions.device_index_.reset();
    cpuOptions.require_gpu_integration_ = false;
    const auto cpuSky                   = RenderFixture(scene, camera, cpuOptions);
    const auto gpuSky                   = RenderFixture(scene, camera, options);
    Require(gpuSky.gpu_integration_, "GPU did not integrate the lighting atlas on the GPU");
    float skyError = 0;
    for (std::size_t index = 0; index < cpuSky.linear_pixels_.size(); ++index) {
        const auto a = cpuSky.linear_pixels_[index];
        const auto b = gpuSky.linear_pixels_[index];
        skyError += std::abs(a.r_ - b.r_) + std::abs(a.g_ - b.g_) + std::abs(a.b_ - b.b_);
        Require(a.a_ == b.a_, "The GPU sky changed pixel coverage");
    }
    Require(
        skyError / (pixelCount * 3) < 0.016f, "GPU IBL or sky mip sampling differs from the CPU");
    Scene empty;
    empty.background_environment_ = scene.background_environment_;
    const auto emptyCpu           = RenderFixture(empty, camera, cpuOptions);
    const auto emptyGpu           = RenderFixture(empty, camera, options);
    Require(emptyGpu.gpu_integration_, "A sky-only scene did not use GPU integration");
    Require(
        std::abs(emptyCpu.linear_pixels_.front().r_ - emptyGpu.linear_pixels_.front().r_) < 0.001f,
        "Device sky radiance differs from the CPU");

    std::promise<void>        preview;
    std::promise<TraceResult> completion;
    auto                      previewReady  = preview.get_future();
    auto                      finished      = completion.get_future();
    auto                      cancelOptions = options;
    cancelOptions.samples_per_pixel_        = 4096;
    cancelOptions.progress_interval_spp_    = 1;
    TraceCallbacks callbacks;
    callbacks.progress_ = [&](const TraceProgress& frame) {
        if (frame.completed_samples_ == 1 && frame.image_.size_ == options.size_) {
            preview.set_value();
        }
    };
    callbacks.complete_ = [&](TraceResult result) { completion.set_value(std::move(result)); };
    auto cancel         = Tracer::RenderAsync(scene, camera, cancelOptions, callbacks);
    if (previewReady.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        cancel.request_stop();
        std::abort();
    }
    cancel.request_stop();
    if (finished.wait_for(std::chrono::seconds(60)) != std::future_status::ready) {
        std::abort();
    }
    const auto cancelled = finished.get();
    Require(
        cancelled.cancelled_ && cancelled.linear_pixels_.empty() && cancelled.error_.empty(),
        "GPU integration did not cancel after a completed preview");

    /*
     * A smooth top layer on a black substrate isolates the contribution of the coat.
     * Verify positive reflected energy as well as agreement with the CPU estimator.
     */
    Scene coated;
    coated.environment_           = scene.environment_;
    coated.environment_rotation_  = scene.environment_rotation_;
    standard.color_               = {0, 0, 0, 1};
    standard.metalness_           = 1;
    standard.clearcoat_           = 1;
    standard.clearcoat_roughness_ = 0.2f;
    coated.CreateChild<Mesh>(Geometry::Plane(3, 3), standard);
    const auto coatedCpu  = RenderFixture(coated, camera, cpuOptions);
    const auto coatedGpu  = RenderFixture(coated, camera, options);
    float      coatError  = 0;
    float      coatEnergy = 0;
    for (std::size_t index = 0; index < coatedCpu.linear_pixels_.size(); ++index) {
        const auto a = coatedCpu.linear_pixels_[index];
        const auto b = coatedGpu.linear_pixels_[index];
        coatError += std::abs(a.r_ - b.r_) + std::abs(a.g_ - b.g_) + std::abs(a.b_ - b.b_);
        coatEnergy += b.r_ + b.g_ + b.b_;
    }
    Require(
        coatedGpu.gpu_integration_ && coatEnergy > 0.01f * pixelCount &&
            coatError / (pixelCount * 3) < 0.004f,
        "GPU clearcoat omitted or changed the rotated environment response");

    /*
     * No device currently integrates thin-film interference. A rejected job must retain
     * the selected adapter even when the caller enables the legacy host fallback flag.
     */
    standard.iridescence_ = 0.75f;
    scene.CreateChild<Mesh>(Geometry::Plane(0.1f, 0.1f), standard);
    const auto rejected =
        RenderFixture(scene, camera, options, TraceError::INTEGRATION_UNAVAILABLE);
    Require(
        !rejected && rejected.device_ && rejected.device_->index_ == selected.index_ &&
            !rejected.gpu_integration_ && rejected.linear_pixels_.empty(),
        "Strict GPU mode did not identify the device that rejected the scene");
    options.require_gpu_integration_ = false;
    const auto defaultRejected =
        RenderFixture(scene, camera, options, TraceError::INTEGRATION_UNAVAILABLE);
    Require(defaultRejected.linear_pixels_.empty(), "Default GPU mode used host shading");
    options.allow_host_fallback_ = true;
    const auto locked = RenderFixture(scene, camera, options, TraceError::INTEGRATION_UNAVAILABLE);
    Require(
        !locked && locked.linear_pixels_.empty() && locked.backend_ == backend,
        "Legacy host fallback flag changed the selected GPU integrator");

    /**
     * Automatic selection commits to the preferred adapter before material packing.
     * A rejected material must not restart the job on a lower-tier adapter.
     */
    const auto automatic = Tracer::CheckBackend(TraceBackend::AUTO);
    Require(automatic.available_ && !automatic.devices_.empty(), "No automatic GPU candidate");
    options.device_index_.reset();
    options.backend_ = TraceBackend::AUTO;
    const auto pinned = RenderFixture(scene, camera, options, TraceError::INTEGRATION_UNAVAILABLE);
    Require(
        pinned.device_ && pinned.device_->index_ == automatic.devices_.front().index_ &&
            pinned.backend_ == automatic.devices_.front().backend_ &&
            pinned.backend_ != TraceBackend::CPU && pinned.linear_pixels_.empty(),
        "Automatic device selection retried a different backend");
}

/**
 * @brief Measure warmed, repeatable full renders in both geometry and shading-limited cases.
 */
void MeasureTrace() {
    constexpr PixelSize kSize{512, 320};
    for (const auto segments : {32u, 256u}) {
        for (const auto backend : {TraceBackend::CPU, TraceBackend::AUTO}) {
            std::array<double, 3> timings;
            TraceBackend          actual{};
            for (auto& seconds : timings) {
                const auto start  = std::chrono::steady_clock::now();
                const auto result = Render(backend, false, false, kSize, {}, nullptr, segments);
                Require(result.error_.empty(), result.error_);
                Require(result.image_.size_ == kSize, "Performance check returned no image");
                actual = result.backend_;
                seconds =
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            }
            std::ranges::sort(timings);
            const auto triangles = 2 * segments * (segments / 2 - 1);
            std::cout << "512x320 at 16 SPP, " << triangles << " triangles, backend "
                      << static_cast<int>(actual) << ": " << timings[1] << " s median\n";
        }
    }
}

/**
 * @brief Measure complete CPU and GPU integration on the same opaque scene.
 */
void MeasureDeviceIntegration() {
    Scene scene;
    scene.background_ = Color{0.08f, 0.13f, 0.2f, 1};
    MeshStandardMaterial material;
    material.color_     = {0.75f, 0.22f, 0.06f, 1};
    material.roughness_ = 0.32f;
    scene.CreateChild<Mesh>(Geometry::Sphere(1, 256, 128), material);
    auto light = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 3.5f);
    light->position_.Set(1, 2, 4);
    PerspectiveCamera camera;
    for (const auto backend :
         {TraceBackend::CPU,
          TraceBackend::METAL_RAY_TRACING,
          TraceBackend::METAL_COMPUTE,
          TraceBackend::VULKAN_RAY_TRACING,
          TraceBackend::VULKAN_COMPUTE,
          TraceBackend::CUDA,
          TraceBackend::D3D12_COMPUTE,
          TraceBackend::DIRECTX_COMPUTE}) {
        if (!Tracer::CheckBackend(backend).available_) {
            continue;
        }
        const TraceOptions options{
            .size_                    = {512, 320},
            .samples_per_pixel_       = 16,
            .max_bounces_             = 4,
            .backend_                 = backend,
            .require_gpu_integration_ = backend != TraceBackend::CPU
        };
        (void)RenderFixture(scene, camera, options);
        std::array<double, 3> timings;
        for (auto& seconds : timings) {
            const auto start  = std::chrono::steady_clock::now();
            const auto result = RenderFixture(scene, camera, options);
            Require(
                result.gpu_integration_ == options.require_gpu_integration_,
                "Measured the wrong integrator");
            seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        }
        std::ranges::sort(timings);
        std::cout << "Opaque full integration, 512x320 at 16 SPP, backend "
                  << static_cast<int>(backend) << ": " << timings[1] << " s median\n";
    }
}

#if defined(NXR_TEST_METAL_TRACER)
/**
 * @brief Measure traversal without material shading, including native dispatch and readback.
 */
void MeasureMetalTraversal() {
    const auto support = Tracer::CheckBackend(TraceBackend::METAL_RAY_TRACING);
    if (!support.available_) {
        return;
    }
    using namespace Detail;
    Scene scene;
    scene.CreateChild<Mesh>(Geometry::Sphere(1, 256, 128), MeshBasicMaterial{});
    PerspectiveCamera camera;
    TraceStopSource   stop;
    auto              captured = CaptureTraceScene(scene, camera, TraceOptions{});
    PrepareTraceGeometry(captured, stop.get_token());
    const auto primitives = std::span<const TracePrimitive>{captured.primitives_};
    const auto nodes      = BuildTraceBvh(primitives, stop.get_token());
    const auto trace      = MakeMetalTracer(primitives, {}, true, support.devices_.front().index_);
    constexpr std::size_t kBatch = 65536, kBatches = 4;
    std::vector<TraceRay> rays(kBatch * kBatches);
    for (std::size_t index = 0; index < rays.size(); ++index) {
        const auto x = (static_cast<float>(index % 512) + 0.5f) * (2.2f / 512) - 1.1f;
        const auto y = (static_cast<float>(index / 512) + 0.5f) * (2.2f / 512) - 1.1f;
        rays[index]  = {
            {x, y,  3, 0},
            {0, 0, -1, 8}
        };
    }
    std::vector<TraceHit> cpu(rays.size()), gpu(rays.size());
    const auto            gpuTrace = [&] {
        for (std::size_t batch = 0; batch < kBatches; ++batch) {
            trace(
                std::span{rays}.subspan(batch * kBatch, kBatch),
                std::span{gpu}.subspan(batch * kBatch, kBatch));
        }
    };
    const auto cpuTrace = [&] {
        const auto                cores = std::max(1u, std::thread::hardware_concurrency());
        std::vector<std::jthread> workers;
        workers.reserve(cores);
        for (unsigned core = 0; core < cores; ++core) {
            workers.emplace_back([&, core] {
                const auto first = rays.size() * core / cores;
                const auto end   = rays.size() * (core + 1) / cores;
                for (auto index = first; index < end; ++index) {
                    cpu[index] = TraceClosest(nodes, primitives, rays[index]);
                }
            });
        }
    };
    const auto measure = [](auto&& work) {
        work();
        std::array<double, 5> timings;
        for (auto& seconds : timings) {
            const auto start = std::chrono::steady_clock::now();
            work();
            seconds =
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        }
        std::ranges::sort(timings);
        return timings[timings.size() / 2];
    };
    const auto host   = measure(cpuTrace);
    const auto device = measure(gpuTrace);
    const auto center = rays.size() / 2 + 256;
    Require(
        cpu[center].triangle_ != TraceHit::miss_ && gpu[center].triangle_ != TraceHit::miss_ &&
            std::abs(cpu[center].distance_ - gpu[center].distance_) < 1e-4f,
        "CPU and Metal traversed different test geometry");
    std::cout << rays.size() << " rays, " << primitives.size() << " triangles, CPU traversal "
              << host << " s, Metal dispatch and readback " << device << " s median\n";
}
#endif

}  // namespace

/**
 * @brief Run trace checks for the CPU and any explicitly requested GPU variants.
 * @param argc Argument count.
 * @param argv Optional backend and OIDN checks to include.
 * @return Process status.
 */
int main(int argc, char** argv) {
    try {
        const auto start = std::chrono::steady_clock::now();
        const auto cpu   = Render(TraceBackend::CPU);
        CheckImage(cpu);
        CheckCapabilitiesAndProgress(cpu);
        CheckTraceInitialization();
        CheckDefaultTrace();
        CheckTraceDisplayTransfer();
        CheckDenoiseGuideLayout();
        CheckPackedTraceStorage();
        CheckZeroDistanceCrossing(TraceBackend::CPU);
        CheckStratifiedCoverage(TraceBackend::CPU);
        CheckMetalEnergy(TraceBackend::CPU);
        CheckGlossyFilter(TraceBackend::CPU);
        CheckNumericalRange(TraceBackend::CPU);
        CheckDimLighting(TraceBackend::CPU);
        CheckStratifiedLights(TraceBackend::CPU);
        CheckRectAreaOrientation();
        CheckPunctualBoundaries(TraceBackend::CPU);
        CheckLightInventory(TraceBackend::CPU);
        CheckMaterialInventory(TraceBackend::CPU);
        CheckPanoramaRotations();
        CheckEnvironmentInventory(TraceBackend::CPU);
        CheckAdaptivePrecision(TraceBackend::CPU);
        CheckAdaptivePixelOrder(TraceBackend::CPU);
        CheckPbrLobes();
        CheckMeshEmitter(TraceBackend::CPU);
        CheckIndirectBounce();
        CheckDiffuseMaterialResponse();
        CheckCombinedQueries();
        CheckCooperativeTiling();
        CheckAdaptiveTraceWork();
        CheckAdaptiveStrips();
        CheckIndexedTraceWork();
        CheckGpuTileRecovery();
        CheckDielectricSampling();
        CheckGlassTransport();
        CheckEmissionThroughGlass();
        const auto seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
        std::cout << "CPU: " << seconds.count() << " s\n";
        Require(
            cpu.backend_ == TraceBackend::CPU && !cpu.denoised_, "Default CPU settings mismatch");
        const auto cancelled = Render(TraceBackend::CPU, true);
        Require(
            cancelled.cancelled_ && cancelled.error_.empty() && cancelled.linear_pixels_.empty(),
            "Cancelled job returned a partial image or error");
        const auto denoised = Render(TraceBackend::CPU, false, true);
        CheckImage(denoised);
        Require(
            denoised.denoised_ != !denoised.denoise_error_.empty(),
            "OIDN did not report success or a fallback diagnostic");
        const bool checkFilter = std::any_of(argv + 1, argv + argc, [](const char* value) {
            return std::string_view{value} == "oidn";
        });
        const auto checkDevice = [&](TraceBackend backend) {
            CheckBackend(backend, cpu);
            if (checkFilter) {
                CheckFinalDenoise(backend);
            }
        };
        for (int i = 1; i < argc; ++i) {
            const std::string_view arg{argv[i]};
            if (arg == "perf") {
                MeasureTrace();
                MeasureDeviceIntegration();
#if defined(NXR_TEST_METAL_TRACER)
                MeasureMetalTraversal();
#endif
            } else if (arg == "oidn") {
                Require(denoised.denoised_, denoised.denoise_error_);
                const auto filtered = Render(TraceBackend::AUTO, false, true);
                Require(filtered.denoised_, filtered.error_ + filtered.denoise_error_);
                Require(
                    filtered.gpu_integration_ == (filtered.backend_ != TraceBackend::CPU),
                    "Denoising changed the integration device");
                CheckFinalDenoise(TraceBackend::CPU);
                CheckFinalDenoise(TraceBackend::AUTO);
            } else if (arg == "auto") {
                CheckBackend(TraceBackend::AUTO, cpu);
            } else if (arg == "metal-compute") {
                checkDevice(TraceBackend::METAL_COMPUTE);
                CheckDeviceIntegration(TraceBackend::METAL_COMPUTE);
                CheckGlassTransport(TraceBackend::METAL_COMPUTE);
            } else if (arg == "metal-native") {
                checkDevice(TraceBackend::METAL_RAY_TRACING);
                CheckDeviceIntegration(TraceBackend::METAL_RAY_TRACING);
                CheckIndirectBounce(TraceBackend::METAL_RAY_TRACING);
                CheckGlassTransport(TraceBackend::METAL_RAY_TRACING);
            } else if (arg == "vulkan-compute") {
                checkDevice(TraceBackend::VULKAN_COMPUTE);
                CheckDeviceIntegration(TraceBackend::VULKAN_COMPUTE);
                CheckIndirectBounce(TraceBackend::VULKAN_COMPUTE);
                CheckGlassTransport(TraceBackend::VULKAN_COMPUTE);
            } else if (arg == "vulkan-native") {
                checkDevice(TraceBackend::VULKAN_RAY_TRACING);
                CheckDeviceIntegration(TraceBackend::VULKAN_RAY_TRACING);
                CheckGlassTransport(TraceBackend::VULKAN_RAY_TRACING);
            } else if (arg == "cuda") {
                checkDevice(TraceBackend::CUDA);
                CheckDeviceIntegration(TraceBackend::CUDA);
                CheckGlassTransport(TraceBackend::CUDA);
            } else if (arg == "d3d12-compute") {
                checkDevice(TraceBackend::D3D12_COMPUTE);
                CheckDeviceIntegration(TraceBackend::D3D12_COMPUTE);
                CheckGlassTransport(TraceBackend::D3D12_COMPUTE);
            } else if (arg == "directx") {
                checkDevice(TraceBackend::DIRECTX_COMPUTE);
                CheckDeviceIntegration(TraceBackend::DIRECTX_COMPUTE);
                CheckGlassTransport(TraceBackend::DIRECTX_COMPUTE);
            } else {
                throw std::runtime_error("Unknown trace backend test argument");
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
