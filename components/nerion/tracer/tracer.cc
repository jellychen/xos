/**
 * @file tracer.cc
 * @brief Capture a scene and complete rendering asynchronously on a cancellable worker.
 */

#include "tracer.h"

#include "trace-denoise.h"
#include "trace-device.h"
#include "trace-display.h"
#include "trace-device-scene.h"
#include "trace-integrator.h"
#include "trace-exception.h"
#include "trace-platform.h"
#include "../core/parallel-work.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <exception>
#include <optional>
#include <stdexcept>
#if !NXR_TRACER_COOPERATIVE
#include <thread>
#endif

namespace XOS::Nerion {
namespace {

using namespace Detail;

/**
 * @brief Automatic priority from native hardware traversal through GPU and CPU BVH traversal.
 */
constexpr std::array kAutoDevices{
    TraceBackend::METAL_RAY_TRACING,
    TraceBackend::VULKAN_RAY_TRACING,
    TraceBackend::METAL_COMPUTE,
    TraceBackend::VULKAN_COMPUTE,
    TraceBackend::CUDA,
    TraceBackend::DIRECTX_COMPUTE,
    TraceBackend::WEBGPU_COMPUTE,
    TraceBackend::CPU};

/**
 * @brief Check dimensions and controls before borrowing the scene or allocating image data.
 * @param options Render options copied from the caller.
 * @throws std::invalid_argument If any image or sampling bound is invalid.
 */
void ValidateTraceOptions(const TraceOptions& options) {
    const auto size = options.size_;
    if (options.device_index_ && options.backend_ == TraceBackend::AUTO) {
        throw std::invalid_argument(
            "Select an explicit trace backend when specifying a device index");
    }
    const auto tile = options.tile_size_;
    if ((tile.width_ != 0 || tile.height_ != 0) &&
        (tile.width_ <= 0 || tile.height_ <= 0 ||
         static_cast<std::uint64_t>(tile.width_) * tile.height_ > options.gpu_batch_size_)) {
        throw std::invalid_argument("Path tracing tile dimensions must fit the GPU batch size");
    }
    if (size.width_ <= 0 || size.height_ <= 0 || size.width_ > 32768 || size.height_ > 32768 ||
        static_cast<std::uint64_t>(size.width_) * size.height_ > 268435456 ||
        !options.samples_per_pixel_ || options.max_bounces_ > 1024 || options.cpu_threads_ > 256 ||
        !options.gpu_batch_size_ || options.gpu_batch_size_ > 262144 ||
        options.gpu_dispatch_target_ms_ > 1000 || !std::isfinite(options.exposure_) ||
        std::abs(options.exposure_) > 32 || !std::isfinite(options.noise_threshold_) ||
        options.noise_threshold_ < 0 || !options.adaptive_batch_spp_ ||
        options.adaptive_batch_spp_ > 64 ||
        static_cast<unsigned>(options.denoise_quality_) >
            static_cast<unsigned>(TraceDenoiseQuality::FAST)) {
        throw std::invalid_argument("Invalid path tracing size, sampling settings or exposure");
    }
}

/**
 * @brief Check whether the current build has the requested adapter.
 * @param backend Explicit device kind.
 * @return True for compiled adapters, whose runtime support is evaluated separately.
 */
bool IsCompiled(TraceBackend backend) noexcept {
    switch (backend) {
    case TraceBackend::CPU: return true;
#if defined(NXR_TRACER_HAS_METAL)
    case TraceBackend::METAL_COMPUTE:
    case TraceBackend::METAL_RAY_TRACING: return true;
#endif
#if defined(NXR_TRACER_HAS_VULKAN)
    case TraceBackend::VULKAN_COMPUTE:
    case TraceBackend::VULKAN_RAY_TRACING: return true;
#endif
#if defined(NXR_TRACER_HAS_CUDA)
    case TraceBackend::CUDA: return true;
#endif
#if defined(NXR_TRACER_HAS_DIRECTX)
    case TraceBackend::DIRECTX_COMPUTE: return true;
#endif
#if defined(NXR_TRACER_HAS_WEBGPU) && NXR_TRACER_COOPERATIVE
    case TraceBackend::WEBGPU_COMPUTE: return true;
#endif
    default: return false;
    }
}

/**
 * @brief List compatible devices from the current backend provider.
 * @param backend Explicit compiled adapter.
 * @return Runtime device metadata and index for every compatible device.
 */
std::vector<TraceDeviceInfo> DiscoverDevices(TraceBackend backend) {
    switch (backend) {
    case TraceBackend::CPU:
        return {
            {TraceBackend::CPU, 0, "Host CPU", TraceDeviceType::CPU}
        };
#if defined(NXR_TRACER_HAS_METAL)
    case TraceBackend::METAL_COMPUTE:
    case TraceBackend::METAL_RAY_TRACING:
        return ListMetalTraceDevices(backend == TraceBackend::METAL_RAY_TRACING);
#endif
#if defined(NXR_TRACER_HAS_VULKAN)
    case TraceBackend::VULKAN_COMPUTE:
    case TraceBackend::VULKAN_RAY_TRACING:
        return ListVulkanTraceDevices(backend == TraceBackend::VULKAN_RAY_TRACING);
#endif
#if defined(NXR_TRACER_HAS_CUDA)
    case TraceBackend::CUDA: return ListCudaTraceDevices();
#endif
#if defined(NXR_TRACER_HAS_DIRECTX)
    case TraceBackend::DIRECTX_COMPUTE: return ListDirectXTraceDevices();
#endif
#if defined(NXR_TRACER_HAS_WEBGPU) && NXR_TRACER_COOPERATIVE
    case TraceBackend::WEBGPU_COMPUTE: return ListWebGpuTraceDevices();
#endif
    default: return {};
    }
}

/**
 * @brief Classify adapters by traversal capability before considering discrete hardware.
 * @param backend Explicit adapter to rank.
 * @return Priority tier, lower first.
 */
int BackendTier(TraceBackend backend) noexcept {
    switch (backend) {
    case TraceBackend::METAL_RAY_TRACING:
    case TraceBackend::VULKAN_RAY_TRACING: return 0;
    case TraceBackend::CPU:                return 2;
    default:                               return 1;
    }
}

/**
 * @brief Rank a runtime device using known dedicated ray-tracing capabilities.
 * @param device Compatible device with its driver capability metadata.
 * @return Automatic selection tier.
 */
int DeviceTier(const TraceDeviceInfo& device) noexcept {
    const auto tier = BackendTier(device.backend_);
    return tier == 0 && device.hardware_ray_tracing_ == false ? 1 : tier;
}

/**
 * @brief Order runtime candidates for automatic mode and explicit backend defaults.
 * @param devices Candidate list, initially in backend and runtime enumeration order.
 */
void SortDevices(std::vector<TraceDeviceInfo>& devices) {
    std::stable_sort(devices.begin(), devices.end(), [](const auto& a, const auto& b) {
        const auto tierA = DeviceTier(a);
        const auto tierB = DeviceTier(b);
        if (tierA != tierB) {
            return tierA < tierB;
        }
        return a.type_ == TraceDeviceType::DISCRETE_GPU && b.type_ != TraceDeviceType::DISCRETE_GPU;
    });
}

/**
 * @brief Probe backends and produce a ranked list of render candidates.
 * @param options Explicit or automatic device selection.
 * @param tier Automatic capability tier to discover, or empty for a complete inventory.
 * @return Compatible devices in attempt order.
 * @throws std::runtime_error If an explicit backend or indexed device is absent.
 */
std::vector<TraceDeviceInfo> CandidateDevices(
    const TraceOptions& options,
    std::optional<int>  tier = {}) {
    std::vector<TraceDeviceInfo> devices;
    if (options.backend_ == TraceBackend::AUTO) {
        for (const auto backend : kAutoDevices) {
            if (tier && BackendTier(backend) != *tier) {
                continue;
            }
            auto status = Tracer::CheckBackend(backend);
            for (auto& device : status.devices_) {
                devices.push_back(std::move(device));
            }
        }
    } else {
        auto status = Tracer::CheckBackend(options.backend_);
        if (!status.available_) {
            throw TraceException{TraceError::BACKEND_UNAVAILABLE, status.reason_};
        }
        devices = std::move(status.devices_);
    }
    if (const auto index = options.device_index_) {
        std::erase_if(devices, [&](const auto& item) { return item.index_ != *index; });
        if (devices.empty()) {
            throw TraceException{
                TraceError::DEVICE_UNAVAILABLE,
                "Requested path tracing device index is unavailable"};
        }
    }
    SortDevices(devices);
    return devices;
}

/**
 * @brief Attempt candidates in priority order without opening unused lower-tier runtimes.
 * @tparam Visit Callback returning true after an accepted attempt.
 * @param options Requested selection policy or device.
 * @param stop Cancellation observed between discovery and attempts.
 * @param visit Operation to try on a compatible adapter.
 */
template <class Visit>
void VisitTraceDevices(const TraceOptions& options, TraceStopToken stop, const Visit& visit) {
    const auto attempt = [&](std::span<const TraceDeviceInfo> devices) {
        for (const auto& device : devices) {
            if (stop.stop_requested() || visit(device)) {
                return true;
            }
        }
        return false;
    };
    if (options.backend_ != TraceBackend::AUTO) {
        if (!stop.stop_requested()) {
            (void)attempt(CandidateDevices(options));
        }
        return;
    }
    auto       native = CandidateDevices(options, 0);
    const auto accelerated =
        std::ranges::find_if(native, [](const auto& device) { return DeviceTier(device) != 0; });
    if (attempt(std::span{native.begin(), accelerated}) || stop.stop_requested()) {
        return;
    }
    // Driver-managed ray tracing without dedicated hardware competes in the GPU compute tier.
    auto compute = CandidateDevices(options, 1);
    compute.insert(
        compute.begin(),
        std::make_move_iterator(accelerated),
        std::make_move_iterator(native.end()));
    SortDevices(compute);
    if (!attempt(compute) && !stop.stop_requested()) {
        (void)attempt(CandidateDevices(options, 2));
    }
}

/**
 * @brief Select the compiled runtime adapter for this job.
 * @param device Explicit adapter and device index.
 * @param scene Prepared world triangles.
 * @param nodes Software BVH, empty for native ray tracing.
 * @return Batch intersection callable with resources owned for the duration of the render.
 */
TraceQueries CreateTraceQueries(
    const TraceDeviceInfo&     device,
    const TraceScene&          scene,
    std::span<const TraceNode> nodes) {
    const auto backend = device.backend_;
    switch (backend) {
    case TraceBackend::CPU:
        return [&scene, nodes](std::span<const TraceRay> rays, std::span<TraceHit> hits) {
            for (std::size_t i = 0; i < rays.size(); ++i) {
                hits[i] = TraceClosest(nodes, scene.primitives_, rays[i]);
            }
        };
#if defined(NXR_TRACER_HAS_METAL)
    case TraceBackend::METAL_COMPUTE:
    case TraceBackend::METAL_RAY_TRACING:
        return MakeMetalTracer(
            scene.primitives_, nodes, backend == TraceBackend::METAL_RAY_TRACING, device.index_);
#endif
#if defined(NXR_TRACER_HAS_VULKAN)
    case TraceBackend::VULKAN_COMPUTE:
    case TraceBackend::VULKAN_RAY_TRACING:
        return MakeVulkanTracer(
            scene.primitives_, nodes, backend == TraceBackend::VULKAN_RAY_TRACING, device.index_);
#endif
#if defined(NXR_TRACER_HAS_CUDA)
    case TraceBackend::CUDA: return MakeCudaTracer(scene.primitives_, nodes, device.index_);
#endif
#if defined(NXR_TRACER_HAS_DIRECTX)
    case TraceBackend::DIRECTX_COMPUTE:
        return MakeDirectXTracer(scene.primitives_, nodes, device.index_);
#endif
#if defined(NXR_TRACER_HAS_WEBGPU) && NXR_TRACER_COOPERATIVE
    case TraceBackend::WEBGPU_COMPUTE:
        return MakeWebGpuTracer(scene.primitives_, nodes, device.index_);
#endif
    default:
        throw std::runtime_error("Requested path tracing backend is unavailable in this build");
    }
}

/**
 * @brief Prepare a tile kernel for the selected GPU and captured scene.
 * @param device Selected adapter.
 * @param primitives Prepared world-space triangles.
 * @param packed Immutable device shading inputs.
 * @param options Per-job dispatch controls.
 * @param nodes Linear BVH for a compute backend.
 * @param stop Cancellation shared with the host job.
 * @return Owning GPU tile renderer when the scene can be integrated on the adapter.
 */
TraceTileRenderer CreateTraceTileRenderer(
    const TraceDeviceInfo&                           device,
    [[maybe_unused]] std::span<const TracePrimitive> primitives,
    [[maybe_unused]] const TraceDeviceScene&         packed,
    [[maybe_unused]] const TraceOptions&             options,
    [[maybe_unused]] std::span<const TraceNode>      nodes,
    [[maybe_unused]] TraceStopToken                  stop) {
    switch (device.backend_) {
#if defined(NXR_TRACER_HAS_METAL)
    case TraceBackend::METAL_COMPUTE:
    case TraceBackend::METAL_RAY_TRACING:
        return MakeMetalPathTracer(
            primitives,
            packed,
            options,
            nodes,
            device.backend_ == TraceBackend::METAL_RAY_TRACING,
            device.index_,
            stop);
#endif
#if defined(NXR_TRACER_HAS_VULKAN)
    case TraceBackend::VULKAN_COMPUTE:
    case TraceBackend::VULKAN_RAY_TRACING:
        return MakeVulkanPathTracer(
            primitives,
            packed,
            options,
            nodes,
            device.backend_ == TraceBackend::VULKAN_RAY_TRACING,
            device.index_,
            stop);
#endif
#if defined(NXR_TRACER_HAS_CUDA)
    case TraceBackend::CUDA:
        return MakeCudaPathTracer(primitives, packed, options, nodes, device.index_, stop);
#endif
#if defined(NXR_TRACER_HAS_DIRECTX)
    case TraceBackend::DIRECTX_COMPUTE:
        return MakeDirectXPathTracer(primitives, packed, options, nodes, device.index_, stop);
#endif
#if defined(NXR_TRACER_HAS_WEBGPU) && NXR_TRACER_COOPERATIVE
    case TraceBackend::WEBGPU_COMPUTE:
        return MakeWebGpuPathTracer(primitives, packed, options, nodes, device.index_, stop);
#endif
    default: return {};
    }
}

/**
 * @brief Map a linear HDR channel to a display-ready sRGB byte through a filmic curve.
 * @param radiance Linear radiance.
 * @param exposure Linear exposure multiplier.
 * @param maxLinear Highest linear value needed for the display curve.
 * @return Encoded byte in [0, 255].
 */
std::uint8_t EncodeTraceChannel(float radiance, float exposure, float maxLinear) noexcept {
    const auto x = std::clamp(radiance, 0.0f, maxLinear) * exposure;
    const auto filmic =
        std::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), 0.0f, 1.0f);
    return EncodeTraceSrgb(filmic);
}

/**
 * @brief Convert a resolved frame or an intermediate accumulation to a display image.
 * @param pixels Linear pixels, or unnormalized sums when samples is nonzero.
 * @param options Output size and exposure.
 * @param samples Number of samples in the input sums, or zero for a resolved frame.
 * @param stop Cancellation checked during output conversion.
 * @param integrator Optional accumulation with per-pixel sample counts for a preview.
 * @return Owned display-ready pixels.
 */
Image EncodeTraceImage(
    std::span<const Color> pixels,
    const TraceOptions&    options,
    unsigned               samples,
    TraceStopToken         stop,
    const TraceIntegrator* integrator = nullptr) {
    Image image;
    image.size_ = options.size_;
    image.pixels_.resize(pixels.size() * 4);
    const auto scale     = std::exp2(options.exposure_);
    const auto maxLinear = 1e4f / scale;
    const auto encode    = [&](std::size_t begin, std::size_t end) {
        for (auto i = begin; i < end; ++i) {
            if (((i - begin) & 1023u) == 0 && stop.stop_requested()) {
                return;
            }
            const auto pixel = integrator ? integrator->Resolve(i, samples) : pixels[i];
            auto*      rgba  = image.pixels_.data() + 4 * i;
            rgba[0]          = EncodeTraceChannel(pixel.r_, scale, maxLinear);
            rgba[1]          = EncodeTraceChannel(pixel.g_, scale, maxLinear);
            rgba[2]          = EncodeTraceChannel(pixel.b_, scale, maxLinear);
            rgba[3]          = static_cast<std::uint8_t>(std::lround(pixel.a_ * 255));
        }
    };
    if (kParallelWorkEnabled && pixels.size() >= 65536) {
        ParallelForRanges(std::size_t{0}, pixels.size(), 4096, encode);
    } else {
        encode(0, pixels.size());
    }
    if (stop.stop_requested()) {
        return {};
    }
    return image;
}

/**
 * @brief Deliver one complete intermediate frame without interrupting the render on callback
 * errors.
 * @param integrator Accumulated samples for the selected device.
 * @param options Render and preview settings.
 * @param callbacks Optional preview callback.
 * @param backend Device kind for the preview.
 * @param samples Number of completed samples per pixel.
 * @param stop Cancellation token checked during preview encoding.
 */
void DeliverProgress(
    const TraceIntegrator& integrator,
    const TraceOptions&    options,
    const TraceCallbacks&  callbacks,
    TraceBackend           backend,
    unsigned               samples,
    TraceStopToken         stop) {
    if (!callbacks.progress_ || !options.progress_interval_spp_ ||
        samples >= options.samples_per_pixel_ || samples % options.progress_interval_spp_ ||
        stop.stop_requested()) {
        return;
    }
    TraceProgress progress{
        samples,
        options.samples_per_pixel_,
        backend,
        EncodeTraceImage(integrator.Accumulated(), options, samples, stop, &integrator),
        integrator.Sampling(samples)};
    if (!stop.stop_requested()) {
        try {
            callbacks.progress_(progress);
        } catch (...) {
            // Preview callbacks cannot interrupt the terminal result.
        }
    }
}

/**
 * @brief Convert the last accumulation and apply the requested final image filter.
 * @param integrator Finished path accumulation.
 * @param options Render and output settings.
 * @param device Adapter selected for the final image.
 * @param samples Actual completed sample index, limited by the adaptive criterion.
 * @param stop Cancellation during image conversion or denoising.
 * @return Terminal image.
 */
TraceResult FinishTrace(
    TraceIntegrator&       integrator,
    const TraceOptions&    options,
    const TraceDeviceInfo& device,
    unsigned               samples,
    TraceStopToken         stop) {
    TraceResult result;
    result.backend_         = device.backend_;
    result.device_          = device;
    result.gpu_integration_ = integrator.UsesDeviceIntegration();
    if (stop.stop_requested()) {
        return result;
    }
    result.sampling_      = integrator.Sampling(samples);
    result.linear_pixels_ = integrator.Finish(stop);
    if (!stop.stop_requested() && options.denoise_) {
        try {
            result.denoised_ = DenoiseTraceImage(
                result.linear_pixels_,
                options.size_,
                integrator.Guides(),
                options.denoise_quality_,
                stop,
                result.denoise_error_);
        } catch (const std::bad_alloc&) {
            result.denoise_error_ = "Could not allocate OIDN image storage";
        }
    }
    if (!stop.stop_requested()) {
        result.image_ = EncodeTraceImage(result.linear_pixels_, options, 0, stop);
    }
    return result;
}

/**
 * @brief Check whether to allocate first-hit auxiliary buffers for the selected build.
 * @param options Per-render filter request.
 * @return True when the compiled image filter can consume guides.
 */
bool NeedsTraceGuides([[maybe_unused]] const TraceOptions& options) noexcept {
#if defined(NXR_TRACER_HAS_OIDN)
    return options.denoise_ && options.denoise_guides_;
#else
    return false;
#endif
}

/**
 * @brief Report the captured exception without losing its machine-readable category.
 * @param error Exception from trace capture, setup or sampling.
 * @return Failed terminal result without an image.
 */
TraceResult FailedTrace(const std::exception_ptr& error) {
    TraceResult result;
    result.error_code_ = TraceError::RENDER_FAILED;
    try {
        std::rethrow_exception(error);
    } catch (const TraceException& failure) {
        result.error_code_ = failure.code_;
        result.error_      = failure.what();
    } catch (const std::invalid_argument& failure) {
        result.error_code_ = TraceError::INVALID_INPUT;
        result.error_      = failure.what();
    } catch (const std::length_error& failure) {
        result.error_code_ = TraceError::RESOURCE_LIMIT;
        result.error_      = failure.what();
    } catch (const std::bad_alloc&) {
        result.error_code_ = TraceError::OUT_OF_MEMORY;
        result.error_      = "Insufficient memory for path tracing";
    } catch (const std::exception& failure) {
        result.error_ = failure.what();
    } catch (...) {
        result.error_ = "Unknown path tracing failure";
    }
    return result;
}

/**
 * @brief Attach device identity to a runtime or scene compatibility failure.
 * @param device Adapter selected for the attempt.
 * @param code Error category supplied by the backend or scene packer.
 * @param message Diagnostic describing the operation and its failure.
 * @return Terminal result without an image.
 */
TraceResult
TraceDeviceFailure(const TraceDeviceInfo& device, TraceError code, std::string_view message) {
    TraceResult result;
    result.backend_    = device.backend_;
    result.device_     = device;
    result.error_code_ = code;
    result.error_      = device.name_ + " [" + std::to_string(device.index_) + "]: ";
    result.error_.append(message);
    return result;
}

/**
 * @brief Preserve a driver error category while adding the failing device.
 * @param device Adapter selected for the attempt.
 * @param error Exception raised while setting up or operating the adapter.
 * @return Structured failure for the attempt.
 */
TraceResult TraceDeviceFailure(const TraceDeviceInfo& device, std::exception_ptr error) {
    const auto failure = FailedTrace(error);
    const auto code = failure.error_code_ == TraceError::RENDER_FAILED ? TraceError::DEVICE_FAILURE
                                                                       : failure.error_code_;
    return TraceDeviceFailure(device, code, failure.error_);
}

/**
 * @brief Dispatch a scene-independent operation on a worker or a cooperative event loop.
 * @param work Owned initialization or probe operation.
 * @param schedule Optional user-supplied event-loop dispatcher.
 */
void ScheduleTraceWork(
    std::function<void()>&&                           work,
    const std::function<void(std::function<void()>)>& schedule) {
#if NXR_TRACER_COOPERATIVE && defined(__EMSCRIPTEN__)
    if (schedule) {
        schedule([work = std::move(work)]() mutable { ScheduleTraceEventLoop(std::move(work)); });
    } else {
        ScheduleTraceEventLoop(std::move(work));
    }
#else
    if (schedule) {
        schedule(std::move(work));
        return;
    }
#if !NXR_TRACER_COOPERATIVE
    std::thread(std::move(work)).detach();
#else
    throw std::invalid_argument("This WebAssembly runtime requires a trace task scheduler");
#endif
#endif
}

/**
 * @brief Verify selection by running a known triangle through the path or CPU query kernel.
 * @param options Device selection, with all unrelated fields at their defaults.
 * @param stop Cancellation for preparation and dispatch.
 * @return Initialized device or the first failure reported by a candidate.
 */
TraceInitialization InitializeTraceDevice(const TraceOptions& options, TraceStopToken stop) {
    ValidateTraceOptions(options);
#if defined(NXR_TRACER_HAS_WEBGPU) && NXR_TRACER_COOPERATIVE
    if (options.backend_ == TraceBackend::AUTO ||
        options.backend_ == TraceBackend::WEBGPU_COMPUTE) {
        InitializeWebGpuTraceDevices();
    }
#endif
    TraceScene scene;
    scene.primitives_.push_back(
        {{{glm::vec4{-1, -1, 0, 1}, glm::vec4{1, -1, 0, 1}, glm::vec4{0, 1, 0, 1}}}});
    const glm::vec4  expected{0.25f, 0.5f, 0.75f, 1.0f};
    TraceDeviceScene probe{};
    probe.view_.fill(glm::vec4{0});
    probe.view_[0]  = {0, 0, 1, 0.1f};
    probe.view_[1]  = {0, 0, -1, 2};
    probe.view_[2]  = {1, 0, 0, 1};
    probe.view_[3]  = {0, 1, 0, 0};
    probe.vertices_ = {
        {0, 0, 1, 0},
        {1, 1, 1, 1},
        {0, 0, 1, 0},
        {1, 1, 1, 1},
        {0, 0, 1, 0},
        {1, 1, 1, 1}
    };
    probe.faces_ = {
        {0, 1,                                  2, 0},
        {0, 0, std::bit_cast<std::uint32_t>(1.0f), 0}
    };
    probe.materials_ = {
        expected, {0, 0, 0, 0},
         {0, 1, 0, 0},
         {0, 0, 0, 0},
         {0, 0, 0, 0}
    };
    TraceOptions probeOptions       = options;
    probeOptions.size_              = {1, 1};
    probeOptions.samples_per_pixel_ = 1;
    probeOptions.max_bounces_       = 0;
    const TraceRay ray{
        {0, 0,  1, 0},
        {0, 0, -1, 2}
    };
    const auto          nodes = BuildTraceBvh(scene.primitives_, stop);
    TraceInitialization result;
    VisitTraceDevices(options, stop, [&](const TraceDeviceInfo& device) {
        try {
            const auto tree =
                BackendTier(device.backend_) == 0 ? std::span<const TraceNode>{} : std::span{nodes};
            if (device.backend_ == TraceBackend::CPU) {
                const auto query = CreateTraceQueries(device, scene, tree);
                TraceHit   hit;
                query(std::span{&ray, 1}, std::span{&hit, 1});
                if (hit.triangle_ != 0 || !(std::abs(hit.distance_ - 1.0f) <= 1e-4f)) {
                    throw std::runtime_error(
                        "Trace initialization produced an invalid intersection");
                }
            } else {
                const auto render = CreateTraceTileRenderer(
                    device, scene.primitives_, probe, probeOptions, tree, stop);
                if (stop.stop_requested()) {
                    return true;
                }
                if (!render) {
                    throw std::runtime_error("Trace initialization could not create a path kernel");
                }
                TraceGpuWork work{probeOptions};
                Color        pixel{0, 0, 0, 0};
                render(0, {1, 1}, 0, 1, std::span{&pixel, 1}, work, stop);
                if (!stop.stop_requested() &&
                    !(std::abs(pixel.r_ - expected.x) <= 1e-4f &&
                      std::abs(pixel.g_ - expected.y) <= 1e-4f &&
                      std::abs(pixel.b_ - expected.z) <= 1e-4f && pixel.a_ == 1.0f)) {
                    throw std::runtime_error(
                        "Trace initialization produced an invalid path sample");
                }
            }
            result         = {};
            result.device_ = device;
            return true;
        } catch (const std::exception&) {
            if (result.error_code_ == TraceError::NONE) {
                auto failure       = TraceDeviceFailure(device, std::current_exception());
                result.error_code_ = failure.error_code_;
                result.error_      = std::move(failure.error_);
            }
            return options.device_index_.has_value();
        }
    });
    return result;
}

/**
 * @brief Deliver exactly one terminal callback after the job ended.
 * @param callbacks Callback owned by the render.
 * @param result Completed result or error.
 * @param stop Shared cancellation state which takes precedence over partial output.
 */
void DeliverTraceResult(
    const TraceCallbacks& callbacks,
    TraceResult&&         result,
    TraceStopToken        stop) {
    if (stop.stop_requested()) {
        result            = {};
        result.cancelled_ = true;
    }
    try {
        callbacks.complete_(std::move(result));
    } catch (...) {
        // An application callback cannot propagate through the render worker.
    }
}

#if !NXR_TRACER_COOPERATIVE

/**
 * @brief Render an owned capture, trying the next ranked adapter on recoverable runtime failures.
 * @param scene Snapshot whose acceleration data is prepared on this worker.
 * @param options Render controls.
 * @param callbacks Progress delivery for complete sampling passes.
 * @param stop Cancellation during preparation and dispatch.
 * @return Terminal result from the successful backend, or cancellation.
 */
TraceResult RenderCaptured(
    TraceScene&           scene,
    const TraceOptions&   options,
    const TraceCallbacks& callbacks,
    TraceStopToken        stop) {
    if (stop.stop_requested()) {
        return {};
    }
    bool                                  prepared{};
    bool                                  packedOnce{};
    bool                                  gpuAvailable{};
    std::optional<TraceDeviceScene>       packed;
    std::optional<TraceResult>            result, failure;
    std::optional<std::vector<TraceNode>> software;
    std::string_view                      unsupported;
    const auto interval = callbacks.progress_ && options.progress_interval_spp_
                              ? options.progress_interval_spp_
                              : options.samples_per_pixel_;
    unsigned   lastPreview{};
    const bool allowHost = options.allow_host_fallback_ && !options.require_gpu_integration_;
    VisitTraceDevices(options, stop, [&](const TraceDeviceInfo& device) {
        const auto cpu = device.backend_ == TraceBackend::CPU;
        if (cpu && (options.require_gpu_integration_ || (gpuAvailable && !allowHost))) {
            return false;
        }
        gpuAvailable = gpuAvailable || !cpu;
        if (!prepared) {
            PrepareTraceGeometry(scene, stop);
            prepared = true;
        }
        if (!cpu && !packedOnce) {
            packed     = PackTraceDeviceScene(scene, stop, unsupported);
            packedOnce = true;
        }
        if (stop.stop_requested()) {
            return true;
        }
        if (!cpu && !packed && !allowHost) {
            result = TraceDeviceFailure(device, TraceError::INTEGRATION_UNAVAILABLE, unsupported);
            return true;
        }
        const auto native = BackendTier(device.backend_) == 0;
        if (!native && !software) {
            software = BuildTraceBvh(scene.primitives_, stop);
        }
        if (stop.stop_requested()) {
            return true;
        }
        const auto nodes = native ? std::span<const TraceNode>{} : std::span{*software};
        try {
            TraceTileRenderer renderTile;
            if (!cpu && packed) {
                try {
                    renderTile = CreateTraceTileRenderer(
                        device, scene.primitives_, *packed, options, nodes, stop);
                } catch (const std::exception&) {
                    if (!allowHost) {
                        throw;
                    }
                }
                if (stop.stop_requested()) {
                    return true;
                }
                if (!renderTile && !allowHost) {
                    throw TraceException{
                        TraceError::INTEGRATION_UNAVAILABLE,
                        "The selected device could not initialize the path integrator"};
                }
            }
            TraceIntegrator integrator{
                scene,
                options,
                renderTile ? TraceQueries{} : CreateTraceQueries(device, scene, nodes),
                cpu,
                !renderTile && NeedsTraceGuides(options),
                stop,
                std::move(renderTile)};
            unsigned samples = 0;
            while (samples < options.samples_per_pixel_ && !stop.stop_requested()) {
                const auto check = integrator.NextCheck(samples);
                const auto end = samples + std::min(check - samples, interval - samples % interval);
                integrator.RenderPass(samples, end, stop);
                samples = end;
                if (end == check && options.noise_threshold_ > 0 &&
                    integrator.Sampling(samples).target_met_) {
                    break;
                }
                if (end > lastPreview && end < options.samples_per_pixel_ && end % interval == 0 &&
                    !stop.stop_requested()) {
                    DeliverProgress(integrator, options, callbacks, device.backend_, end, stop);
                    lastPreview = end;
                }
            }
            result = FinishTrace(integrator, options, device, samples, stop);
            return true;
        } catch (const std::exception&) {
            if (cpu) {
                throw;
            }
            if (!failure) {
                failure = TraceDeviceFailure(device, std::current_exception());
            }
            return options.device_index_.has_value();
        }
    });
    if (result) {
        return std::move(*result);
    }
    if (failure) {
        return std::move(*failure);
    }
    if (!stop.stop_requested()) {
        throw TraceException{
            TraceError::INTEGRATION_UNAVAILABLE,
            "No compatible GPU is available for device integration"};
    }
    return {};
}

#else

/**
 * @brief Retain incremental CPU work between callbacks on the submitting event loop.
 */
class CooperativeTrace final : public std::enable_shared_from_this<CooperativeTrace> {
public:

    /**
     * @brief Retain an unmodified scene capture until the scheduler starts the render.
     * @param capture Scene snapshot, if capture succeeded.
     * @param failure Submission failure forwarded to the terminal callback.
     * @param options Per-job sampling options.
     * @param callbacks Host scheduler and result callbacks.
     * @param stop Shared cancellation state.
     */
    CooperativeTrace(
        std::optional<TraceScene>&& capture,
        std::exception_ptr          failure,
        const TraceOptions&         options,
        const TraceCallbacks&       callbacks,
        TraceStopToken              stop)
        : capture_(std::move(capture)),
          failure_(failure),
          options_(options),
          callbacks_(callbacks),
          stop_(std::move(stop)) {
    }

    /**
     * @brief Defer the next batch of tiles through the application scheduler.
     */
    void Schedule() {
        ScheduleTraceWork([self = shared_from_this()] { self->Advance(); }, callbacks_.schedule_);
    }

private:

    /**
     * @brief Initialize the CPU adapter or advance the current sampling pass for a few
     * milliseconds.
     */
    void Advance() {
        TraceResult result;
        try {
            if (failure_) {
                std::rethrow_exception(failure_);
            }
            if (!stop_.stop_requested()) {
                const bool allowHost =
                    options_.allow_host_fallback_ && !options_.require_gpu_integration_;
                if (devices_.empty()) {
#if defined(NXR_TRACER_HAS_WEBGPU)
                    if (options_.backend_ == TraceBackend::AUTO ||
                        options_.backend_ == TraceBackend::WEBGPU_COMPUTE) {
                        InitializeWebGpuTraceDevices();
                    }
#endif
                    devices_ = CandidateDevices(options_);
                    PrepareTraceGeometry(*capture_, stop_);
                    if (devices_.front().backend_ != TraceBackend::CPU) {
                        std::string_view unsupported;
                        packed_ = PackTraceDeviceScene(*capture_, stop_, unsupported);
                        if (!packed_ && !allowHost && !stop_.stop_requested()) {
                            DeliverTraceResult(
                                callbacks_,
                                TraceDeviceFailure(
                                    devices_.front(),
                                    TraceError::INTEGRATION_UNAVAILABLE,
                                    unsupported),
                                stop_);
                            return;
                        }
                    }
                    bvh_ = BuildTraceBvh(capture_->primitives_, stop_);
                }
                const auto& device = devices_[device_index_];
                try {
                    if (!integrator_) {
                        const bool        gpu    = device.backend_ != TraceBackend::CPU;
                        const bool        hasGpu = devices_.front().backend_ != TraceBackend::CPU;
                        TraceTileRenderer renderTile;
                        if (gpu && packed_) {
                            try {
                                renderTile = CreateTraceTileRenderer(
                                    device, capture_->primitives_, *packed_, options_, bvh_, stop_);
                            } catch (const std::exception&) {
                                if (!allowHost) {
                                    throw;
                                }
                            }
                        }
                        if (stop_.stop_requested()) {
                            DeliverTraceResult(callbacks_, std::move(result), stop_);
                            return;
                        }
                        if (!renderTile &&
                            (options_.require_gpu_integration_ || (hasGpu && !allowHost))) {
                            if (device_failure_) {
                                DeliverTraceResult(callbacks_, std::move(*device_failure_), stop_);
                                return;
                            }
                            throw TraceException{
                                TraceError::INTEGRATION_UNAVAILABLE,
                                "No selected GPU can initialize the path integrator"};
                        }
                        integrator_.emplace(
                            *capture_,
                            options_,
                            renderTile ? TraceQueries{}
                                       : CreateTraceQueries(device, *capture_, bvh_),
                            device.backend_ == TraceBackend::CPU,
                            !renderTile && NeedsTraceGuides(options_),
                            stop_,
                            std::move(renderTile));
                    }
                    RenderTiles();
                    if (!stop_.stop_requested() && sample_ < options_.samples_per_pixel_ &&
                        !(options_.noise_threshold_ > 0 &&
                          integrator_->Sampling(sample_).target_met_)) {
                        Schedule();
                        return;
                    }
                    result = FinishTrace(*integrator_, options_, device, sample_, stop_);
                } catch (const std::exception&) {
                    if (device.backend_ == TraceBackend::CPU) {
                        throw;
                    }
                    auto failure = TraceDeviceFailure(device, std::current_exception());
                    if (!options_.device_index_ && device_index_ + 1 < devices_.size()) {
                        if (!device_failure_) {
                            device_failure_ = std::move(failure);
                        }
                        ++device_index_;
                        integrator_.reset();
                        cursor_ = {};
                        sample_ = 0;
                        Schedule();
                        return;
                    }
                    result = std::move(failure);
                }
            }
        } catch (...) {
            result = FailedTrace(std::current_exception());
        }
        integrator_.reset();
        capture_.reset();
        DeliverTraceResult(callbacks_, std::move(result), stop_);
    }

    /**
     * @brief Render small tiles and yield regularly so the host can handle cancellation and UI
     * work.
     */
    void RenderTiles() {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
        const auto preview  = callbacks_.progress_ ? options_.progress_interval_spp_ : 0;
        while (!stop_.stop_requested() && sample_ < options_.samples_per_pixel_) {
            const auto check        = integrator_->NextCheck(sample_);
            const auto untilCheck   = check - sample_;
            const auto untilPreview = preview ? preview - sample_ % preview : untilCheck;
            // GPU submissions yield at each dispatch. Cooperative host shading keeps small
            // steps even when the statistical group or preview interval is large.
            const auto limit = options_.noise_threshold_ > 0 && integrator_->UsesDeviceIntegration()
                                   ? untilCheck
                                   : 4u;
            const auto end   = sample_ + std::min({limit, untilPreview, untilCheck});
            if (integrator_->RenderCooperativeTile(cursor_, sample_, end, stop_)) {
                cursor_ = {};
                sample_ = end;
                if (end == check && options_.noise_threshold_ > 0 &&
                    integrator_->Sampling(sample_).target_met_) {
                    return;
                }
                if (sample_ > last_preview_) {
                    DeliverProgress(
                        *integrator_,
                        options_,
                        callbacks_,
                        devices_[device_index_].backend_,
                        sample_,
                        stop_);
                    if (preview && sample_ % preview == 0) {
                        last_preview_ = sample_;
                    }
                }
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                return;
            }
        }
    }

    /**
     * @brief Borrow-free submission data and error from synchronous scene capture.
     */
    std::optional<TraceScene> capture_;
    std::exception_ptr        failure_;
    TraceOptions              options_;
    TraceCallbacks            callbacks_;
    TraceStopToken            stop_;

    /**
     * @brief CPU device and owned BVH, which outlive the integrator's query references.
     */
    std::vector<TraceDeviceInfo>    devices_;
    std::size_t                     device_index_{};
    std::optional<TraceResult>      device_failure_;
    std::optional<TraceDeviceScene> packed_;
    std::vector<TraceNode>          bvh_;
    std::optional<TraceIntegrator>  integrator_;

    /**
     * @brief Progress through the full frame and current sample interval.
     */
    TraceTileCursor cursor_{};
    unsigned        sample_{}, last_preview_{};
};

#endif

}  // namespace

/**
 * @brief Report compile-time and runtime support for one backend.
 * @param backend Adapter to query, or AUTO to find the preferred usable adapter.
 * @return All compatible devices and the diagnostic when no compatible device was found.
 */
TraceBackendSupport Tracer::CheckBackend(TraceBackend backend) {
    TraceBackendSupport status;
    status.backend_ = backend;
    if (backend == TraceBackend::AUTO) {
        status.compiled_ = true;
        VisitTraceDevices(
            TraceOptions{}, TraceStopSource{}.get_token(), [&](const TraceDeviceInfo& device) {
                status.devices_.push_back(device);
                return true;
            });
        status.available_ = !status.devices_.empty();
        return status;
    }
    status.compiled_ = IsCompiled(backend);
    if (!status.compiled_) {
        status.reason_ = "Requested path tracing backend is unavailable in this build";
        return status;
    }
    try {
        status.devices_   = DiscoverDevices(backend);
        status.available_ = !status.devices_.empty();
        if (!status.available_) {
            status.reason_ = "No compatible runtime device for this tracing backend";
        }
    } catch (const std::runtime_error& error) {
        status.reason_ = error.what();
    }
    return status;
}

/**
 * @brief Combine host CPU data and runtime devices in selection priority order.
 * @return Scene-independent capability snapshot.
 */
TraceCapabilities Tracer::GetCapabilities() {
    auto                         caps = ReadTracePlatform();
    std::vector<TraceDeviceInfo> devices;
    for (const auto backend : kAutoDevices) {
        auto status = CheckBackend(backend);
        devices.insert(devices.end(), status.devices_.begin(), status.devices_.end());
        caps.backends_.push_back(std::move(status));
    }
    SortDevices(devices);
    caps.preferred_device_  = std::move(devices.front());
    caps.preferred_backend_ = caps.preferred_device_.backend_;
    return caps;
}

/**
 * @brief Probe asynchronous runtime adapters and deliver a complete capability snapshot.
 * @param completion Owned metadata callback.
 * @param schedule Optional host task scheduler.
 * @throws std::invalid_argument If the callback or a required host scheduler is missing.
 */
void Tracer::GetCapabilitiesAsync(
    std::function<void(TraceCapabilities)>            completion,
    const std::function<void(std::function<void()>)>& schedule) {
    if (!completion) {
        throw std::invalid_argument("A tracer capability callback is required");
    }
    auto probe = [completion = std::move(completion)]() {
        try {
#if defined(NXR_TRACER_HAS_WEBGPU) && NXR_TRACER_COOPERATIVE
            InitializeWebGpuTraceDevices();
#endif
            completion(GetCapabilities());
        } catch (...) {
            // An application callback cannot propagate through the runtime probe.
        }
    };
    ScheduleTraceWork(std::move(probe), schedule);
}

/**
 * @brief Start scene-independent initialization of the selected adapter.
 * @param backend Explicit backend or automatic selection.
 * @param deviceIndex Optional explicit backend-local device index.
 * @param completion Owned callback for the initialization result.
 * @param schedule Optional host task scheduler.
 * @return Shared cancellation state for this initialization.
 */
TraceStopSource Tracer::InitializeAsync(
    TraceBackend                                      backend,
    std::optional<unsigned>                           deviceIndex,
    std::function<void(TraceInitialization)>          completion,
    const std::function<void(std::function<void()>)>& schedule) {
    if (!completion) {
        throw std::invalid_argument("A tracer initialization callback is required");
    }
    TraceStopSource    source;
    const TraceOptions options{.backend_ = backend, .device_index_ = deviceIndex};
    ScheduleTraceWork(
        [completion = std::move(completion), options, stop = source.get_token()] {
            TraceInitialization result;
            try {
                if (!stop.stop_requested()) {
                    result = InitializeTraceDevice(options, stop);
                }
            } catch (...) {
                auto failure       = FailedTrace(std::current_exception());
                result.error_code_ = failure.error_code_;
                result.error_      = std::move(failure.error_);
            }
            if (stop.stop_requested()) {
                result            = {};
                result.cancelled_ = true;
            }
            try {
                completion(std::move(result));
            } catch (...) {
                // Initialization callbacks cannot propagate through a worker or event loop.
            }
        },
        schedule);
    return source;
}

/**
 * @brief Submit a trace through the completion-only convenience overload.
 * @param scene Source scene.
 * @param camera Source camera.
 * @param options Render settings.
 * @param completion Terminal callback.
 * @return Cancellation source shared with the render.
 */
TraceStopSource Tracer::RenderAsync(
    const Scene&                     scene,
    const Camera&                    camera,
    const TraceOptions&              options,
    std::function<void(TraceResult)> completion) {
    return RenderAsync(scene, camera, options, TraceCallbacks{.complete_ = std::move(completion)});
}

/**
 * @brief Freeze scene inputs and start a worker or cooperative event-loop trace.
 * @param scene Borrowed scene graph.
 * @param camera Borrowed camera.
 * @param options Render and preview settings.
 * @param callbacks Result delivery and optional host scheduler.
 * @return Cancellation handle.
 * @throws std::invalid_argument If completion or the required scheduler is empty.
 */
TraceStopSource Tracer::RenderAsync(
    const Scene&          scene,
    const Camera&         camera,
    const TraceOptions&   options,
    const TraceCallbacks& callbacks) {
    if (!callbacks.complete_) {
        throw std::invalid_argument("Path tracing requires a completion callback");
    }
#if NXR_TRACER_COOPERATIVE && !defined(__EMSCRIPTEN__)
    if (!callbacks.schedule_) {
        throw std::invalid_argument("This WebAssembly runtime requires a trace task scheduler");
    }
#endif
    std::optional<TraceScene> snapshot;
    std::exception_ptr        captureError;
    try {
        ValidateTraceOptions(options);
        snapshot.emplace(CaptureTraceScene(scene, camera, options));
    } catch (...) {
        captureError = std::current_exception();
    }
    TraceStopSource source;
#if NXR_TRACER_COOPERATIVE
    auto job = std::make_shared<CooperativeTrace>(
        std::move(snapshot), captureError, options, callbacks, source.get_token());
    job->Schedule();
#else
    std::thread([snapshot = std::move(snapshot),
                 captureError,
                 options,
                 callbacks,
                 stop = source.get_token()]() mutable {
        TraceResult result;
        try {
            if (captureError) {
                std::rethrow_exception(captureError);
            }
            result = RenderCaptured(*snapshot, options, callbacks, stop);
        } catch (...) {
            result = FailedTrace(std::current_exception());
        }
        snapshot.reset();
        DeliverTraceResult(callbacks, std::move(result), stop);
    }).detach();
#endif
    return source;
}

}  // namespace XOS::Nerion
