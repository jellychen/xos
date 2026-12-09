/**
 * @file world-line-benchmark.cc
 * @brief Verify and profile sparse world-space strokes under each graphics backend.
 */

#include "world-line-benchmark.h"
#include "../samples/desktop/wide-line-workload.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/view/scene-view.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace XOS::Nerion::test {

/**
 * @brief Measure paired draws from an immutable line stream with identical materials and camera.
 * @param options Backend selection and native driver configuration.
 * @param bands Number of non-overlapping horizontal regions in the scene.
 * @return Validated RGB fixture with the same pixels as the exhaustive native draw.
 */
Image BenchmarkWorldLines(const IsolatedOptions& options, unsigned bands) {
    using Detail::ReadbackProfile;
    using Clock = ReadbackProfile::Clock;
    // Match the browser fixture and keep all samples on a single warmed device.
    constexpr auto     kSize    = sample::kWideLineWorkloadSize;
    constexpr auto     kCount   = sample::kWideLineWorkloadCount;
    constexpr unsigned kSamples = 13;

    auto profileOptions               = options;
    profileOptions.enable_gpu_timing_ = true;
    const auto         device         = Detail::MakeDevice(profileOptions);
    Detail::Compositor compositor;

    // Both paths retain the same geometry, camera and attachments between frames.
    Scene      scene;
    const auto lines              = sample::AddWideLineWorkload(scene, kCount, true, bands);
    lines->material_.world_units_ = true;
    const auto      camera        = sample::WideLineWorkloadCamera();
    const SceneView view{scene, camera};
    // Plan and render one frame, optionally collecting instance counts and CPU planning time.
    const auto frame =
        [&](bool cull, ReadbackProfile* profile, double* planning, std::size_t* submitted) {
            lines->frustum_culled_ = cull;
            const auto  start      = Clock::now();
            const auto& plan       = compositor.Build(view, kSize, 1, {0, 0, 0, 1});
            if (planning) {
                *planning = ReadbackProfile::Elapsed(start);
            }
            if (submitted) {
                *submitted = 0;
                // The authored interval is submitted whole when there are no narrowed ranges.
                for (const auto& item : plan.draws_) {
                    const auto visible = item.VisibleInstanceRanges();
                    if (visible.empty()) {
                        *submitted += item.range_.count_;
                    } else {
                        for (const auto& range : visible) {
                            *submitted += range.count_;
                        }
                    }
                }
            }
            auto image = device->Readback(plan, profile);
            compositor.Finish(true);
            return image;
        };
    // Verify the saving before timing so a missing stroke cannot produce a faster result.
    std::size_t visible{}, full{};
    const auto  reference  = frame(true, nullptr, nullptr, &visible);
    const auto  exhaustive = frame(false, nullptr, nullptr, &full);
    if (visible == 0 || visible >= full || full != kCount ||
        reference.pixels_ != exhaustive.pixels_) {
        throw std::runtime_error("World-line culling did not preserve pixels and reduce instances");
    }
    // Give both submission paths a warmed pipeline and GPU buffer.
    for (unsigned warm = 0; warm < 4; ++warm) {
        static_cast<void>(frame((warm % 2) == 0, nullptr, nullptr, nullptr));
    }
    // Keep the ordinary wall measurement free of GPU query and diagnostic copy overhead.
    constexpr std::array labels{"CPU plan", "CPU encode", "GPU render", "render + readback"};
    std::array<std::array<std::vector<double>, labels.size()>, 2> timings;
    for (unsigned sampleIndex = 0; sampleIndex < kSamples; ++sampleIndex) {
        for (unsigned order = 0; order < 2; ++order) {
            const auto mode  = (sampleIndex + order) % 2;
            const auto start = Clock::now();
            const auto image = frame(mode != 0, nullptr, nullptr, nullptr);
            timings[mode][3].push_back(ReadbackProfile::Elapsed(start));
            if (image.pixels_ != reference.pixels_) {
                throw std::runtime_error("Measured world-line frame changed the reference pixels");
            }
        }
    }
    // Run timestamp queries in separate frames to avoid changing synchronous wall measurements.
    for (unsigned sampleIndex = 0; sampleIndex < kSamples; ++sampleIndex) {
        for (unsigned order = 0; order < 2; ++order) {
            const auto      mode = (sampleIndex + order) % 2;
            ReadbackProfile profile;
            double          planning;
            static_cast<void>(frame(mode != 0, &profile, &planning, nullptr));
            timings[mode][0].push_back(planning);
            timings[mode][1].push_back(profile.encode_ms_);
            if (profile.gpu_render_ms_) {
                timings[mode][2].push_back(*profile.gpu_render_ms_);
            }
        }
    }
    std::cout << "World lines " << bands << " bands, " << full << " -> " << visible
              << " submitted, exact RGBA, " << kSize.width_ << 'x' << kSize.height_ << '\n';
    if (const auto driver = device->GetDriverName(); !driver.empty()) {
        std::cout << "  Graphics driver " << driver << '\n';
    }
    for (unsigned mode = 0; mode < timings.size(); ++mode) {
        std::cout << (mode == 0 ? "Full submission\n" : "Visible ranges\n");
        for (unsigned stage = 0; stage < labels.size(); ++stage) {
            auto& samples = timings[mode][stage];
            // Some devices expose completion fences without GPU timestamp counters.
            if (samples.empty()) {
                std::cout << "  " << labels[stage] << " p50 unavailable\n";
                continue;
            }
            std::ranges::sort(samples);
            std::cout << "  " << labels[stage] << " p50 " << samples[samples.size() / 2]
                      << " ms from " << samples.size() << " samples\n";
        }
    }
    return reference;
}

}  // namespace XOS::Nerion::test
