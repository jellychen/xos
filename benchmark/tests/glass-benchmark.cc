/**
 * @file glass-benchmark.cc
 * @brief Measure full-frame latency and separate diagnostic stages on a matched glass workload.
 */

#include "glass-benchmark.h"
#include "../samples/desktop/frosted-glass-scene.h"
#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/scene/light/ambient.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/view/scene-view.h"

#include <algorithm>
#include <array>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace XOS::Nerion::test {

/**
 * @brief Time the same chart and pane geometry with four different material modes.
 * @param options Native backend configuration shared by all four modes.
 * @param lighting Whether to render the matched directly lit variant.
 */
void BenchmarkGlass(const IsolatedOptions& options, bool lighting) {
    using Detail::ReadbackProfile;
    constexpr PixelSize  kExtent{1280, 960};
    constexpr unsigned   kWarmup       = 7;
    constexpr unsigned   kSamples      = 21;
    constexpr unsigned   kFrameSamples = 100;
    constexpr std::array kModes{"Opaque PBR", "Alpha blended PBR", "Clear glass", "Frosted glass"};
    constexpr std::array kStages{"CPU plan", "CPU encode", "GPU render", "CPU wait + transfer"};

    auto timedOptions               = options;
    timedOptions.enable_gpu_timing_ = true;
    auto               device       = Detail::MakeDevice(timedOptions);
    Detail::Compositor compositor;
    Scene              scene;
    auto               camera = sample::ConfigureFrostedGlass(scene);
    scene.background_         = Color{0.035f, 0.055f, 0.08f, 1};
    const SceneView view{scene, camera};
    SceneView       stagedView{scene, camera};
    // A zero-strength filter preserves the pixels and exercises the intermediate composite.
    stagedView.SetFilters({ViewFilter::Grayscale(0)});
    const auto         children = scene.Children();
    std::vector<Mesh*> panes;
    std::vector<float> roughness;
    for (const auto& child : children) {
        auto& mesh = static_cast<Mesh&>(*child);
        if (const auto* physical = mesh.material_.Standard()) {
            panes.push_back(&mesh);
            roughness.push_back(physical->roughness_);
        }
    }
    if (panes.size() != 4) {
        throw std::logic_error("The glass benchmark requires four physical materials");
    }
    if (lighting) {
        // Match BenchmarkGlass in three-scene.mjs in linear RGB and world coordinates.
        scene.Add(std::make_shared<AmbientLight>(Color{0.75f, 0.85f, 1, 1}, 0.3f));
        auto key = std::make_shared<DirectionalLight>(Color{1, 0.85f, 0.65f, 1}, 1.6f);
        key->position_.Set(2, 3, 4);
        scene.Add(std::move(key));
    }

    // The readback drains each sample, with the copy kept outside the GPU render timestamp.
    const auto render = [&](const SceneView& input,
                            ReadbackProfile* profile,
                            double*          planning,
                            unsigned*        compositePasses = nullptr,
                            bool             expectDirect    = false,
                            bool             update          = true) {
        const auto  start = ReadbackProfile::Clock::now();
        const auto& frame =
            compositor.Build(input, kExtent, 1, {0, 0, 0, 0}, {.linear_hdr_ = true}, update);
        if (planning) {
            *planning = ReadbackProfile::Elapsed(start);
        }
        if (compositePasses) {
            *compositePasses =
                static_cast<unsigned>(std::ranges::count_if(frame.passes_, [](const auto& pass) {
                    return std::holds_alternative<Detail::CompositePass>(pass);
                }));
        }
        // The direct frame replaces every output pixel. An initial clear has no consumer.
        if (expectDirect && (frame.passes_.empty() ||
                             std::holds_alternative<Detail::ClearPass>(frame.passes_.front()))) {
            throw std::runtime_error("Direct HDR scene output did not replace the initial clear");
        }
        auto image = device->Readback(frame, profile);
        compositor.Finish(true);
        return image;
    };
    std::cout << (lighting ? "Lit frosted glass fixture at " : "Frosted glass fixture at ")
              << kExtent.width_ << 'x' << kExtent.height_ << ", " << kSamples
              << " samples per mode and composition path\n";
    if (const auto driver = device->GetDriverName(); !driver.empty()) {
        std::cout << "Graphics driver " << driver << '\n';
    }
    const std::array<const SceneView*, 2> paths{&stagedView, &view};
    for (unsigned mode = 0; mode < kModes.size(); ++mode) {
        // Toggle only the optical path and opacity. Geometry, camera and backdrop remain fixed.
        for (std::size_t i = 0; i < panes.size(); ++i) {
            auto& material                 = panes[i]->material_;
            auto& physical                 = *material.Standard();
            physical.transmission_         = mode >= 2 ? 1.0f : 0.0f;
            physical.roughness_            = mode == 2 ? 0.02f : roughness[i];
            material.transparent_          = mode == 1;
            material.opacity_              = mode == 1 ? 0.58f : 1.0f;
            material.depth_write_override_ = true;
        }
        unsigned   stagedCount = 0, directCount = 0, retainedCount = 0;
        const auto staged   = render(stagedView, nullptr, nullptr, &stagedCount);
        const auto direct   = render(view, nullptr, nullptr, &directCount, true);
        const auto retained = render(view, nullptr, nullptr, &retainedCount, true, false);
        if (stagedCount != 1 || directCount != 0 || retainedCount != 0 ||
            staged.pixels_ != direct.pixels_ || retained.pixels_ != direct.pixels_) {
            throw std::runtime_error(
                "Direct HDR scene output changed the frame or retained a blend");
        }
        // Interleave the paths so clock ramping and thermal drift affect both equally.
        for (unsigned i = 0; i < kWarmup; ++i) {
            for (const auto* path : paths) {
                static_cast<void>(render(*path, nullptr, nullptr));
            }
        }
        std::array<std::array<std::vector<double>, kStages.size()>, paths.size()> timings;
        for (unsigned i = 0; i < kSamples; ++i) {
            for (unsigned order = 0; order < paths.size(); ++order) {
                const auto      path  = (i + order) % paths.size();
                auto&           times = timings[path];
                ReadbackProfile profile;
                double          planning = 0;
                static_cast<void>(render(*paths[path], &profile, &planning));
                times[0].push_back(planning);
                times[1].push_back(profile.encode_ms_);
                if (profile.gpu_render_ms_) {
                    times[2].push_back(*profile.gpu_render_ms_);
                }
                times[3].push_back(profile.complete_ms_);
            }
        }
        std::cout << kModes[mode] << '\n';
        std::cout << std::fixed << std::setprecision(3);
        for (unsigned stage = 0; stage < kStages.size(); ++stage) {
            std::cout << "  " << kStages[stage] << " p50 staged -> direct: ";
            for (unsigned path = 0; path < paths.size(); ++path) {
                auto& times = timings[path][stage];
                std::ranges::sort(times);
                if (times.empty()) {
                    std::cout << "unavailable";
                } else {
                    std::cout << times[times.size() / 2] << " ms";
                }
                std::cout << (path == 0 ? " -> " : "\n");
            }
        }

        // Exercise frame updates with the same periodic camera motion as the WebGL benchmark.
        const auto completeFrame = [&](unsigned index) {
            const auto start    = ReadbackProfile::Clock::now();
            camera.position_.x_ = (static_cast<float>(index % 16) - 8.0f) / 128.0f;
            const auto& frame =
                compositor.Build(view, kExtent, 1, {0, 0, 0, 0}, {.linear_hdr_ = true});
            device->RenderOffscreenAndWait(frame);
            compositor.Finish(true);
            return ReadbackProfile::Elapsed(start);
        };
        for (unsigned i = 0; i < kWarmup; ++i) {
            static_cast<void>(completeFrame(i));
        }
        std::array<double, kFrameSamples> completion{};
        for (unsigned i = 0; i < completion.size(); ++i) {
            completion[i] = completeFrame(i);
        }
        // Compose must consume the moving frame's completed View image without repainting it.
        const auto completed = render(view, nullptr, nullptr, nullptr, true, false);
        const auto repainted = render(view, nullptr, nullptr);
        if (completed.pixels_ != repainted.pixels_ || completed.pixels_ == direct.pixels_) {
            throw std::runtime_error("Offscreen completion did not preserve the animated view");
        }
        camera.position_.x_ = 0.0f;
        std::ranges::sort(completion);
        // Use nearest-rank percentiles on both renderers.
        std::cout << "  Update to GPU completion p50 " << completion[kFrameSamples / 2 - 1]
                  << " ms, p95 " << completion[kFrameSamples * 95 / 100 - 1] << " ms ("
                  << completion.size() << " frames)\n";

        if (options.backend_ == Backend::VULKAN) {
            // Collect extra query markers separately so they cannot change the frame comparison.
            constexpr std::array kCaptureStages{
                "Clear",
                "Scene draw",
                "Scene draw (one pixel)",
                "Output conversion",
                "Backdrop copy",
                "Backdrop mip chain",
                "Glass draw",
                "Glass draw (one pixel)"};
            std::array<std::vector<double>, kCaptureStages.size()> captures;
            constexpr unsigned                                     kCaptureSamples = 9;
            for (unsigned i = 0; i < kCaptureSamples; ++i) {
                ReadbackProfile profile{
                    .measure_scene_output_ = true, .measure_transmission_capture_ = mode >= 2};
                static_cast<void>(render(view, &profile, nullptr));
                ReadbackProfile singlePixel{
                    .measure_scene_output_         = mode < 2,
                    .scene_single_pixel_           = mode < 2,
                    .measure_transmission_capture_ = mode >= 2,
                    .transmission_single_pixel_    = mode >= 2};
                static_cast<void>(render(view, &singlePixel, nullptr));
                const std::array durations{
                    profile.clear_ms_,
                    profile.scene_draw_ms_,
                    singlePixel.scene_draw_ms_,
                    profile.output_ms_,
                    profile.transmission_copy_ms_,
                    profile.transmission_mips_ms_,
                    profile.transmission_draw_ms_,
                    singlePixel.transmission_draw_ms_};
                for (unsigned stage = 0; stage < durations.size(); ++stage) {
                    if (durations[stage]) {
                        captures[stage].push_back(*durations[stage]);
                    }
                }
            }
            for (unsigned stage = 0; stage < captures.size(); ++stage) {
                auto& times = captures[stage];
                if (!times.empty()) {
                    std::ranges::sort(times);
                    std::cout << "  " << kCaptureStages[stage] << " GPU p50 "
                              << times[times.size() / 2] << " ms\n";
                }
            }
        }
    }
}

}  // namespace XOS::Nerion::test
