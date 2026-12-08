/**
 * @file official-frame-sequence.h
 * @brief Shared native capture and timing for deterministic r187 example animations.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_FRAME_SEQUENCE_H
#define NXR_BENCHMARK_OFFICIAL_FRAME_SEQUENCE_H

#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/view/scene-view.h"

#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>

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
 * @brief Capture the canvas-matched 4× MSAA sequence as one vertical comparison sheet.
 * @param renderer Native graphics device used to read the three recorded frames.
 * @param view Scene and camera of the authored example.
 * @param pose Callable that updates the scene to a one-based animation frame.
 * @return Top-down image of animation ticks 1, 44 and 98 in order.
 */
template <class SetPose>
[[nodiscard]] Image
CaptureOfficialFrames(Isolated& renderer, const SceneView& view, const SetPose& pose) {
    // Match the physical canvas and default sRGB encoding used by the browser tests.
    renderer.SetClearColor({0, 0, 0, 1});
    renderer.SetOutputTransform({.srgb_ = true, .srgb_before_resolve_ = true});
    Image sheet{
        {kOfficialCaptureSize.width_,
         kOfficialCaptureSize.height_ * static_cast<int>(kOfficialCaptureFrames.size())},
        {}
    };
    sheet.pixels_.reserve(static_cast<std::size_t>(sheet.size_.width_) * sheet.size_.height_ * 4);
    for (const auto frame : kOfficialCaptureFrames) {
        pose(frame);
        const auto image = renderer.RenderToImage(view, kOfficialCaptureSize);
        sheet.pixels_.insert(sheet.pixels_.end(), image.pixels_.begin(), image.pixels_.end());
    }
    return sheet;
}

/**
 * @brief Report complete frame latency for a native port of an official example.
 * @param options Native backend configuration for the benchmark.
 * @param view Scene and camera of the authored example.
 * @param pose Callable that updates the scene to a one-based animation frame.
 */
template <class SetPose>
void BenchmarkOfficialFrames(
    const IsolatedOptions& options,
    const SceneView&       view,
    const SetPose&         pose) {
    using Detail::ReadbackProfile;
    // Match the browser extent, working output, warmup and number of measured frames.
    constexpr Color           kClear{0, 0, 0, 1};
    constexpr OutputTransform kOutput{.srgb_ = true, .srgb_before_resolve_ = true};
    constexpr unsigned        kWarmup = 7;
    std::array<double, 100>   samples{};
    const auto                device = Detail::MakeDevice(options);
    Detail::Compositor        compositor;

    const auto draw = [&](unsigned frame) {
        const auto start = ReadbackProfile::Clock::now();
        pose(frame);
        const auto& plan = compositor.Build(view, kOfficialCaptureSize, 1, kClear, kOutput);
        device->RenderOffscreenAndWait(plan);
        compositor.Finish(true);
        return ReadbackProfile::Elapsed(start);
    };
    for (unsigned i = 0; i < kWarmup; ++i) {
        static_cast<void>(draw(i + 1));
    }
    for (unsigned i = 0; i < samples.size(); ++i) {
        samples[i] = draw(i + 1);
    }
    std::ranges::sort(samples);
    if (const auto driver = device->GetDriverName(); !driver.empty()) {
        std::cout << "Graphics driver " << driver << '\n';
    }
    // Preserve precision for speedup ratios whose native times can be only a few microseconds.
    std::cout << std::fixed << std::setprecision(6) << "Update to GPU completion p50 "
              << samples[samples.size() / 2 - 1] << " ms, p95 "
              << samples[samples.size() * 95 / 100 - 1] << " ms (" << samples.size()
              << " frames)\n";
}

}  // namespace XOS::Nerion::test
#endif
