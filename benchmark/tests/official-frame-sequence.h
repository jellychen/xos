/**
 * @file official-frame-sequence.h
 * @brief Shared native capture and timing for deterministic r187 example animations.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_FRAME_SEQUENCE_H
#define NXR_BENCHMARK_OFFICIAL_FRAME_SEQUENCE_H

#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/offscreen-completion-profile.h"
#include "../../components/nerion/adapter/readback-profile.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/view/scene-view.h"

#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <span>
#include <stdexcept>
#include <utility>
#include <variant>

namespace XOS::Nerion::test {

/**
 * @brief Native capture dimensions matched by the stock r187 WebGL drawing buffer.
 */
inline constexpr PixelSize kOfficialCaptureSize{640, 432};

/**
 * @brief One-based samples used for image and CPU state comparisons.
 */
inline constexpr std::array kOfficialCaptureFrames{1u, 44u, 98u};

/**
 * @brief Timestamp both rasters and intermediate filtering of a separate glass backdrop.
 * @param options Vulkan device configuration for this diagnostic.
 * @param view Scene and camera of the original example.
 * @param pose Callable that updates the scene to the selected one-based frame.
 * @param output Canvas transform used by the regular native capture and frame benchmark.
 * @param setup Optional preparation of renderer-local resources before measurement.
 * @throws std::invalid_argument If the selected device is not Vulkan.
 * @throws std::runtime_error If the frame or GPU cannot report all transmission intervals.
 */
template <class SetPose, class Setup = decltype([](Detail::Device&, Detail::Compositor&) {})>
void ProfileOfficialGlassFrames(
    const IsolatedOptions& options,
    const SceneView&       view,
    const SetPose&         pose,
    const OutputTransform& output,
    const Setup&           setup = {}) {
    using Detail::ReadbackProfile;
    if (options.backend_ != Backend::VULKAN) {
        throw std::invalid_argument("Official glass stage profiling requires Vulkan");
    }

    auto timedOptions               = options;
    timedOptions.enable_gpu_timing_ = true;
    const auto         device       = Detail::MakeDevice(timedOptions);
    Detail::Compositor compositor{device->MaxSampledTextureExtent()};
    setup(*device, compositor);

    const auto render = [&](unsigned frame, ReadbackProfile* profile) {
        pose(frame);
        const auto& plan = compositor.Build(
            view, kOfficialCaptureSize, 1, {0, 0, 0, 1}, output, true, {}, false, false, true);

        // The diagnostic labels distinguish a separate opaque draw from the beauty raster.
        // Reject a changed plan where depth or color has to resume after a different capture.
        if (plan.passes_.size() != 2) {
            throw std::runtime_error("The official glass frame needs two raster passes");
        }
        const auto* backdrop = std::get_if<Detail::DrawPass>(&plan.passes_.front());
        const auto* beauty   = std::get_if<Detail::DrawPass>(&plan.passes_.back());
        if (!backdrop || backdrop->transmission_start_ || !beauty ||
            beauty->transmission_source_ != backdrop->target_ ||
            !plan.SamplesResolvedTransmission(*beauty)) {
            throw std::runtime_error("The official frame needs a separate full glass backdrop");
        }

        // Readback is issued after the final timestamp and excluded from all GPU intervals.
        static_cast<void>(device->Readback(plan, profile));
        compositor.Finish(true);
    };

    constexpr unsigned kWarmup  = 7;
    constexpr unsigned kSamples = 40;
    for (unsigned frame = 1; frame <= kWarmup; ++frame) {
        render(frame, nullptr);
    }

    constexpr std::array kStages{
        std::pair{            "GPU render",        &ReadbackProfile::gpu_render_ms_},
        std::pair{"Opaque backdrop raster",        &ReadbackProfile::scene_draw_ms_},
        std::pair{         "Backdrop copy", &ReadbackProfile::transmission_copy_ms_},
        std::pair{    "Backdrop mip chain", &ReadbackProfile::transmission_mips_ms_},
        std::pair{        "Display raster", &ReadbackProfile::transmission_draw_ms_},
    };
    std::array<std::array<double, kSamples>, kStages.size()> samples{};
    for (unsigned index = 0; index < kSamples; ++index) {
        ReadbackProfile profile{
            .measure_scene_output_ = true, .measure_transmission_capture_ = true};
        render(index + 1, &profile);
        for (std::size_t stage = 0; stage < kStages.size(); ++stage) {
            // Missing driver timestamps are errors instead of zero-duration intervals.
            const auto elapsed = profile.*kStages[stage].second;
            if (!elapsed) {
                throw std::runtime_error("The official glass frame did not report every stage");
            }
            samples[stage][index] = *elapsed;
        }
    }
    for (std::size_t stage = 0; stage < kStages.size(); ++stage) {
        auto& times = samples[stage];
        std::ranges::sort(times);
        std::cout << kStages[stage].first << " p50 " << times[kSamples / 2 - 1] << " ms, p95 "
                  << times[kSamples * 95 / 100 - 1] << " ms\n";
    }
}

/**
 * @brief Capture canvas-matched 4× MSAA samples as one vertical comparison sheet.
 * @param renderer Native graphics device used to read the three recorded frames.
 * @param view Scene and camera of the authored example.
 * @param pose Callable that updates the scene to a one-based animation frame.
 * @param frames One-based ticks in capture order, using the common sequence by default.
 * @param output Canvas output transform used by the original example.
 * @param standalone Capture through the public single-scene API when the fixture permits it.
 * @return Top-down image of all requested samples.
 */
template <class SetPose>
[[nodiscard]] Image CaptureOfficialFrames(
    Isolated&                 renderer,
    const View&               view,
    const SetPose&            pose,
    std::span<const unsigned> frames = kOfficialCaptureFrames,
    OutputTransform           output = {.srgb_ = true, .srgb_before_resolve_ = true},
    bool                      standalone = false) {
    /*
     * A group has no single lens. Keep the direct-scene path limited to
     * actual SceneViews so a camera array always visits all child viewports.
     */
    const auto* single = standalone ? dynamic_cast<const SceneView*>(&view) : nullptr;
    if (standalone && !single) {
        throw std::invalid_argument("Standalone capture requires one scene view");
    }
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform(output);
    Image sheet{
        {kOfficialCaptureSize.width_,
         kOfficialCaptureSize.height_ * static_cast<int>(frames.size())},
        {}
    };
    sheet.pixels_.reserve(static_cast<std::size_t>(sheet.size_.width_) * sheet.size_.height_ * 4);
    for (const auto frame : frames) {
        pose(frame);
        const auto image = single
            ? renderer.RenderToImage(single->GetScene(), single->Camera(), kOfficialCaptureSize)
            : renderer.RenderToImage(view, kOfficialCaptureSize);
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    return sheet;
}

/**
 * @brief Report complete frame latency for a native port of an official example.
 * @param options Native backend configuration for the benchmark.
 * @param view Scene and camera of the authored example.
 * @param pose Callable that updates the scene to a one-based animation frame.
 * @param output Canvas output transform used by the original example.
 * @param setup Optional preparation of renderer-local resources outside the timing interval.
 * @param standalone Match the single-scene entry point without publishing its paint.
 * @param extent Physical raster shared with the reference capture.
 */
template <class SetPose, class Setup = decltype([](Detail::Device&, Detail::Compositor&) {})>
void BenchmarkOfficialFrames(
    const IsolatedOptions& options,
    const View&            view,
    const SetPose&         pose,
    OutputTransform        output = {.srgb_ = true, .srgb_before_resolve_ = true},
    const Setup&           setup = {},
    bool                   standalone = false,
    PixelSize              extent = kOfficialCaptureSize) {
    using Detail::ReadbackProfile;
    // Match the browser extent, working output, warmup and number of measured frames.
    constexpr Color              kClear{0, 0, 0, 1};
    constexpr unsigned           kWarmup  = 7;
    constexpr unsigned           kSamples = 100;
    std::array<double, kSamples> samples{};

    const auto draw = [&](Detail::Device&                     device,
                          Detail::Compositor&                 compositor,
                          unsigned                            frame,
                          Detail::OffscreenCompletionProfile* trace   = nullptr,
                          double*                             sceneMs = nullptr) {
        const auto start = ReadbackProfile::Clock::now();
        pose(frame);
        const auto& plan = compositor.Build(
            view, extent, 1, kClear, output, true, {}, false, false, standalone);
        // Record stage timings on a separate run so extra clock reads cannot alter the result.
        if (sceneMs) {
            *sceneMs = ReadbackProfile::Elapsed(start);
        }
        device.RenderOffscreenAndWait(plan, trace);
        compositor.Finish(true);
        return ReadbackProfile::Elapsed(start);
    };
    {
        const auto         device = Detail::MakeDevice(options);
        Detail::Compositor compositor{device->MaxSampledTextureExtent()};
        setup(*device, compositor);
        for (unsigned i = 0; i < kWarmup; ++i) {
            static_cast<void>(draw(*device, compositor, i + 1));
        }
        const auto warmPipelines = device->ForwardPipelineBuildCount();
        for (unsigned i = 0; i < samples.size(); ++i) {
            samples[i] = draw(*device, compositor, i + 1);
        }
        if (const auto driver = device->GetDriverName(); !driver.empty()) {
            std::cout << "Graphics driver " << driver << '\n';
        }
        // A steady-state comparison can distinguish pipeline churn from ordinary rendering cost.
        std::cout << "Forward pipeline builds after warmup "
                  << device->ForwardPipelineBuildCount() - warmPipelines << ", resident "
                  << device->ForwardPipelineCacheSize() << '\n';
    }
    std::ranges::sort(samples);
    // Preserve precision for speedup ratios whose native times can be only a few microseconds.
    std::cout << std::fixed << std::setprecision(6) << "Update to GPU completion p50 "
              << samples[samples.size() / 2 - 1] << " ms, p95 "
              << samples[samples.size() * 95 / 100 - 1] << " ms (" << samples.size()
              << " frames)\n";

    constexpr std::array kStages{"scene update + plan", "prepare", "encode", "submit", "wait"};
    std::array<std::array<double, kSamples>, kStages.size()> phases{};
    std::array<double, kSamples> gpuTimes{};
    std::size_t                  gpuSamples = 0;

    // GPU queries require a device configured for timestamps. Keep their overhead out of the
    // headline latency and warm the second device before running the same input sequence.
    auto profiledOptions               = options;
    profiledOptions.enable_gpu_timing_ = true;
    const auto         device          = Detail::MakeDevice(profiledOptions);
    Detail::Compositor compositor{device->MaxSampledTextureExtent()};
    setup(*device, compositor);
    for (unsigned i = 0; i < kWarmup; ++i) {
        Detail::OffscreenCompletionProfile trace;
        static_cast<void>(draw(*device, compositor, i + 1, &trace));
    }
    for (unsigned i = 0; i < samples.size(); ++i) {
        Detail::OffscreenCompletionProfile trace;
        static_cast<void>(draw(*device, compositor, i + 1, &trace, &phases[0][i]));
        phases[1][i] = trace.prepare_ms_;
        phases[2][i] = trace.encode_ms_;
        phases[3][i] = trace.submit_ms_;
        phases[4][i] = trace.wait_ms_;
        if (trace.gpu_render_ms_) {
            gpuTimes[gpuSamples++] = *trace.gpu_render_ms_;
        }
    }
    for (std::size_t i = 0; i < kStages.size(); ++i) {
        auto& times = phases[i];
        std::ranges::sort(times);
        std::cout << "  " << kStages[i] << " p50 " << times[times.size() / 2 - 1] << " ms, p95 "
                  << times[times.size() * 95 / 100 - 1] << " ms\n";
    }
    // An intermittent unsupported or disjoint query must not appear as a zero-duration frame.
    if (gpuSamples == kSamples) {
        std::ranges::sort(gpuTimes);
        std::cout << "  GPU render p50 " << gpuTimes[kSamples / 2 - 1] << " ms, p95 "
                  << gpuTimes[kSamples * 95 / 100 - 1] << " ms\n";
    } else {
        std::cout << "  GPU render timestamps available for " << gpuSamples << '/' << kSamples
                  << " frames\n";
    }
}

}  // namespace XOS::Nerion::test
#endif
