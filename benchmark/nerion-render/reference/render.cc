/**
 * @file render.cc
 * @brief Run the optional Cycles host with isolated per-frame files and no shell.
 */

#include "render.h"
#include "packet.h"
#include "../../../components/nerion-render/tracer/trace-exception.h"
#include "../../../components/nerion-render/tracer/trace-frame.h"
#include "../../../common/files/temporary-directory.h"
#include "../../../common/process/subprocess.h"

#include <array>
#include <cmath>
#include <fstream>
#include <system_error>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Map only devices with a direct equivalent in the host runtime.
 * @param options Explicit backend or an automatic CPU selection.
 * @return Host device token.
 * @throws TraceException When the selected device or sampling mode is unavailable.
 */
std::string_view Device(const TraceOptions& options) {
    if (options.noise_threshold_ > 0) {
        throw TraceException{TraceError::UNSUPPORTED, "Cycles host requires a fixed sample count"};
    }
    switch (options.backend_) {
    case TraceBackend::AUTO:
    case TraceBackend::CPU:
        if (options.require_gpu_integration_ || options.device_index_.value_or(0) != 0) {
            throw TraceException{TraceError::DEVICE_UNAVAILABLE, "Select a specific Cycles GPU"};
        }
        return "CPU";
    case TraceBackend::METAL_COMPUTE:     return "METAL";
    case TraceBackend::METAL_RAY_TRACING: return "METALRT";
    case TraceBackend::CUDA:              return "CUDA";
    default:
        throw TraceException{
            TraceError::UNSUPPORTED, "Requested backend requires native integration"};
    }
}

/**
 * @brief Run the embedded worker with an isolated factory scene and no user startup files.
 * @param directory Exclusive job directory.
 * @param executable Absolute path chosen by the caller.
 * @param device Requested Cycles device token.
 * @throws TraceException When the host fails to start or render.
 */
void Execute(
    const std::filesystem::path& directory,
    const std::filesystem::path& executable,
    std::string_view             device) {
    const auto script = directory / "render.py";
    std::filesystem::copy_file(NXR_RENDER_WORKER, script);

    /*
     * Pass only fixed switches, the job-local script and a validated device token.
     * Capture both streams so a host failure retains its diagnostic.
     */
    const auto             utf8 = script.u8string();
    const std::string_view path{reinterpret_cast<const char*>(utf8.data()), utf8.size()};
    const std::array<std::string_view, 9> arguments{
        "--background",
        "--factory-startup",
        "--disable-autoexec",
        "--python-exit-code",
        "1",
        "--python",
        path,
        "--",
        device};
    Common::Subprocess::RunOptions settings;
    settings.capture_output_ = true;
    const auto child         = Common::Subprocess::Run(executable, arguments, settings);
    if (!child) {
        throw TraceException{TraceError::BACKEND_UNAVAILABLE, child.GetError().code_.message()};
    }
    const auto& status = child.GetValue();
    if (status.ReturnCode() != 0) {
        throw TraceException{
            TraceError::RENDER_FAILED,
            "Cycles failed: " + status.stderr_.value_or("") + status.stdout_.value_or("")};
    }
}

/**
 * @brief Read an exact, finite frame after successful host termination.
 * @param directory Job directory containing the device name and linear pixels.
 * @param options Fixed sample budget and display exposure.
 * @return Owned frame with actual device and path statistics.
 * @throws std::exception For a missing, truncated or nonfinite result.
 */
TraceResult ReadFrame(const std::filesystem::path& directory, const TraceOptions& options) {
    static_assert(sizeof(Color) == 4 * sizeof(float));
    const auto file  = directory / "frame.bin";
    const auto count = std::size_t(options.size_.width_) * options.size_.height_;
    if (std::filesystem::file_size(file) != count * sizeof(Color)) {
        throw std::runtime_error("Unexpected Cycles frame size");
    }
    TraceResult result;
    result.linear_pixels_.resize(count);
    std::ifstream pixels;
    pixels.exceptions(std::ios::badbit | std::ios::failbit);
    pixels.open(file, std::ios::binary);
    pixels.read(reinterpret_cast<char*>(result.linear_pixels_.data()), count * sizeof(Color));

    /*
     * Reject nonfinite values before the native display LUT computes integer indices.
     */
    for (const auto& pixel : result.linear_pixels_) {
        if (!std::isfinite(pixel.r_) || !std::isfinite(pixel.g_) || !std::isfinite(pixel.b_) ||
            !(pixel.a_ >= 0 && pixel.a_ <= 1)) {
            throw TraceException{TraceError::NUMERICAL_FAILURE, "Invalid Cycles pixel"};
        }
    }

    /*
     * Cycles uses its own device ordinals. The optional host filter is pinned to CPU.
     */
    TraceDeviceInfo device;
    std::ifstream   name(directory / "device.txt");
    if (!std::getline(name, device.name_) || device.name_.empty()) {
        throw std::runtime_error("Missing Cycles device name");
    }
    device.backend_ = options.backend_ == TraceBackend::AUTO ? TraceBackend::CPU : options.backend_;
    device.index_   = options.device_index_.value_or(0);
    device.type_ =
        device.backend_ == TraceBackend::CPU ? TraceDeviceType::CPU : TraceDeviceType::UNKNOWN;
    result.backend_         = device.backend_;
    result.gpu_integration_ = device.backend_ != TraceBackend::CPU;
    result.device_          = std::move(device);
    result.denoised_        = options.denoise_;
    result.denoise_guides_  = result.denoised_ && options.denoise_guides_;
    if (result.denoised_) {
        result.denoise_device_ = "Cycles CPU OIDN";
    }
    const auto samples = options.samples_per_pixel_;
    result.sampling_   = {samples, samples, double(samples), count * samples};
    result.image_      = DisplayTraceFrame(result.linear_pixels_, options);
    return result;
}

}

/**
 * @brief Validate host selection, freeze the current pose, render and release temporary files.
 * @param scene Source graph borrowed for the capture.
 * @param camera Active projection and world pose.
 * @param options Sampling controls and device preference.
 * @param executable Caller-selected host program.
 * @return Fully resolved scene-linear and display images.
 * @throws std::exception For invalid options, missing resources or backend failures.
 */
TraceResult RenderCycles(
    const Scene&                 scene,
    const Camera&                camera,
    const TraceOptions&          options,
    const std::filesystem::path& executable) {
    ValidateTraceFrame(options);
    const auto device = Device(options);
    if (!executable.is_absolute() || !std::filesystem::is_regular_file(executable)) {
        throw TraceException{
            TraceError::BACKEND_UNAVAILABLE, "Expected an absolute Cycles host path"};
    }
    auto temporary = Common::TemporaryDirectory::Create();
    if (!temporary) {
        throw std::system_error(temporary.GetError());
    }

    /*
     * Release expanded geometry before the host builds its own acceleration structures.
     */
    const auto& directory = temporary.GetValue().Path();
    {
        auto captured = CaptureTraceScene(scene, camera, options);
        PrepareTraceGeometry(captured, {});
        WritePacket(directory, captured, options, nullptr, 1.f, &scene);
    }
    Execute(directory, executable, device);
    return ReadFrame(directory, options);
}

}
