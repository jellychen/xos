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
namespace {

/**
 * @brief Compare the one-texel and full-size captures of the same uniform glass backdrop.
 * @param device Active backend with optional timestamp queries already enabled.
 * @param compositor Frame planner used by the benchmark.
 * @param scene Glass scene with no opaque geometry.
 * @param view Camera and view of that scene.
 * @param extent Physical framebuffer size in pixels.
 */
void BenchmarkUniformBackdrop(
    Detail::Device&     device,
    Detail::Compositor& compositor,
    Scene&              scene,
    const SceneView&    view,
    PixelSize           extent) {
    constexpr unsigned   kSamples = 18;
    constexpr std::array kColors{
        Color{    0,     0,     0,     0},
        Color{0.13f, 0.27f, 0.45f, 0.75f},
        Color{0.41f, 0.15f, 0.05f, 0.36f}
    };
    std::array<std::vector<double>, 2> completed;
    std::array<std::vector<double>, 2> captures;
    // The first retained pane is a physical material. Change its optical settings only in the
    // correctness probes so the main workload and the browser timing retain the same inputs.
    auto&      glass      = *static_cast<Mesh&>(*scene.Children().front()).material_.Standard();
    const auto dispersion = glass.dispersion_;
    const auto distance   = glass.attenuation_distance_;
    const auto color      = glass.attenuation_color_;
    for (unsigned sample = 0; sample < kSamples; ++sample) {
        // Warm the same HDR transmission mode measured below. The last probes change color and
        // coverage and switch attachment formats and sample counts to exercise cached resources.
        const bool stress = sample >= kSamples - 6;
        scene.background_ = kColors[stress ? sample % kColors.size() : 0];
        scene.SetMsaaSamples(stress && sample % 2 ? 4 : 1);
        if (stress) {
            // Alternate absorption so the one-texel shortcut must preserve each wavelength's
            // path length as well as the coverage of a tint-free dispersive pane.
            glass.dispersion_           = 1.2f;
            glass.attenuation_distance_ = sample % 2 ? 1.25f : distance;
            glass.attenuation_color_    = {0.55f, 0.8f, 0.9f, 1};
        }
        const auto& plan = compositor.Build(
            view, extent, 1, {0, 0, 0, 0}, {.linear_hdr_ = !stress || sample % 2 != 0});
        // This fixture has no shadows or auxiliary passes. Its material and draw arrays are
        // identical in both plans. The reference fills a separate full-size backdrop explicitly.
        Detail::Frame full{
            .targets_          = plan.targets_,
            .output_target_    = plan.output_target_,
            .draws_            = plan.draws_,
            .lighting_         = plan.lighting_,
            .raster_materials_ = plan.raster_materials_,
            .hdr_              = plan.hdr_,
            .passes_           = plan.passes_};
        const auto found = std::ranges::find_if(full.passes_, [](const auto& operation) {
            const auto* draw = std::get_if<Detail::DrawPass>(&operation);
            return draw && draw->HasUniformTransmissionBackdrop();
        });
        if (found == full.passes_.end()) {
            throw std::runtime_error("Expected a uniform transmission draw in the benchmark");
        }
        auto& draw = std::get<Detail::DrawPass>(*found);
        if (device.GetBackend() == Backend::VULKAN) {
            // Vulkan has already cleared the main color attachment when it reads this source.
            draw.transmission_source_ = draw.target_;
        } else {
            // These backends can read a prefilled source before opening their main color pass.
            const auto                target     = static_cast<unsigned>(full.targets_.size());
            const auto&               viewTarget = full.targets_[draw.target_];
            const Detail::FrameTarget backdrop{
                .size_ = viewTarget.size_, .image_ = {}, .hdr_ = viewTarget.hdr_};
            full.targets_.push_back(backdrop);
            draw.transmission_source_ = target;
            full.passes_.insert(found, Detail::ClearPass{target, draw.clear_color_});
        }

        const std::array<const Detail::Frame*, 2> frames{&full, &plan};
        std::array<Image, 2>                      images;
        for (unsigned order = 0; order < frames.size(); ++order) {
            const auto index = (sample + order) % frames.size();
            // The complete GPU frame is timed without image transfer and with both plans built.
            if (!stress) {
                const auto start = Detail::ReadbackProfile::Clock::now();
                device.RenderOffscreenAndWait(*frames[index]);
                if (sample >= 3) {
                    completed[index].push_back(Detail::ReadbackProfile::Elapsed(start));
                }
            }
            Detail::ReadbackProfile profile{.measure_transmission_capture_ = true};
            images[index] = device.Readback(*frames[index], &profile);
            if (!stress && sample >= 3 && profile.transmission_copy_ms_ &&
                profile.transmission_mips_ms_) {
                captures[index].push_back(
                    *profile.transmission_copy_ms_ + *profile.transmission_mips_ms_);
            }
        }
        compositor.Finish(true);
        if (images[0].pixels_ != images[1].pixels_) {
            if (images[0].pixels_.size() != images[1].pixels_.size()) {
                throw std::runtime_error("Uniform glass backdrop changed the readback size");
            }
            const auto first = std::ranges::mismatch(images[0].pixels_, images[1].pixels_);
            const auto byte  = static_cast<std::size_t>(first.in1 - images[0].pixels_.begin());
            throw std::runtime_error(
                "Uniform glass backdrop changed sample " + std::to_string(sample) +
                ", pixel " + std::to_string(byte / 4) + ", channel " +
                std::to_string(byte % 4) + ": full " + std::to_string(*first.in1) +
                ", one texel " + std::to_string(*first.in2));
        }
    }
    glass.dispersion_           = dispersion;
    glass.attenuation_distance_ = distance;
    glass.attenuation_color_    = color;
    std::cout << "Uniform glass backdrop passed byte-for-byte frame comparison\n";
    std::ranges::sort(completed[0]);
    std::ranges::sort(completed[1]);
    std::cout << "  Uniform complete GPU frame p50 full -> one texel: "
              << completed[0][completed[0].size() / 2] << " ms -> "
              << completed[1][completed[1].size() / 2] << " ms\n";
    if (!captures[0].empty() && !captures[1].empty()) {
        // Publish the cost of replacing the capture only. The readback is outside this interval.
        std::ranges::sort(captures[0]);
        std::ranges::sort(captures[1]);
        std::cout << "  Uniform backdrop GPU p50 full -> one texel: "
                  << captures[0][captures[0].size() / 2] << " ms -> "
                  << captures[1][captures[1].size() / 2] << " ms\n";
    }
}

}  // namespace

/**
 * @brief Time the same chart and pane geometry with four different material modes.
 * @param options Native backend configuration shared by all four modes.
 * @param lighting Whether to render the matched directly lit variant.
 * @param capture Whether to return the centered image for comparison after timing.
 * @return The uniform opaque scene image when requested, otherwise an empty image.
 */
Image BenchmarkGlass(const IsolatedOptions& options, bool lighting, bool capture) {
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
    /**
     * @brief Time the same moving camera sequence as the browser, through GPU completion.
     * @return Ordered frame durations without a readback, in milliseconds.
     */
    const auto completeFrames = [&] {
        const auto complete = [&](unsigned index) {
            const auto start    = ReadbackProfile::Clock::now();
            camera.position_.x_ = (static_cast<float>(index % 16) - 8.0f) / 128.0f;
            const auto& frame =
                compositor.Build(view, kExtent, 1, {0, 0, 0, 0}, {.linear_hdr_ = true});
            device->RenderOffscreenAndWait(frame);
            compositor.Finish(true);
            return ReadbackProfile::Elapsed(start);
        };
        // Let the backend initialize the scene and output pipelines before recording durations.
        for (unsigned i = 0; i < kWarmup; ++i) {
            static_cast<void>(complete(i));
        }
        std::array<double, kFrameSamples> durations{};
        for (unsigned i = 0; i < durations.size(); ++i) {
            durations[i] = complete(i);
        }
        std::ranges::sort(durations);
        return durations;
    };
    /**
     * @brief Print the nearest-rank percentiles used by the browser's fence benchmark.
     * @param durations Sorted completed-frame samples in milliseconds.
     */
    const auto printCompletion = [&](const std::array<double, kFrameSamples>& durations) {
        std::cout << "  Update to GPU completion p50 " << durations[kFrameSamples / 2 - 1]
                  << " ms, p95 " << durations[kFrameSamples * 95 / 100 - 1] << " ms ("
                  << durations.size() << " frames)\n";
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

        const auto completion = completeFrames();
        // Compose must consume the moving frame's completed View image without repainting it.
        const auto completed = render(view, nullptr, nullptr, nullptr, true, false);
        const auto repainted = render(view, nullptr, nullptr);
        if (completed.pixels_ != repainted.pixels_ || completed.pixels_ == direct.pixels_) {
            throw std::runtime_error("Offscreen completion did not preserve the animated view");
        }
        camera.position_.x_ = 0.0f;
        printCompletion(completion);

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
    // The first child is the patterned opaque chart. Keep all four glass panes and lights.
    scene.Remove(*scene.Children().front());
    BenchmarkUniformBackdrop(*device, compositor, scene, view, kExtent);
    // Both engines use the same opaque clear with the original frosted panes and lights.
    scene.SetMsaaSamples(1);
    scene.background_ = Color{0.035f, 0.055f, 0.08f, 1};
    std::cout << "Uniform opaque backdrop\n";
    printCompletion(completeFrames());
    // The browser exports the same centered view after benchmarking its last moving pose.
    camera.position_.x_ = 0;
    return capture ? render(view, nullptr, nullptr) : Image{};
}

}  // namespace XOS::Nerion::test
