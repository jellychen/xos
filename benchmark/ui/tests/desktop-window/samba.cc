/**
 * @file samba.cc
 * @brief Checks native frame submission and retained animation images across renderer recreation.
 */

#include "samba.h"

#include "../../../samples/samba/scene.h"
#include "../../../../components/nerion/platform/shell/window.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>

/**
 * @brief Reload the model on each device lifetime and export the same two deterministic poses.
 * @param options Explicit backend and loader settings to preserve across window recreation.
 * @param model Path to the Three.js sample GLB.
 * @param captures Optional output directory. PNG readbacks run outside the timed frame loop.
 * @param stills Present only the reference poses and hold each for window-system capture.
 */
void VerifySambaWindow(
    const XOS::Nerion::DesktopWindowOptions& options,
    const std::filesystem::path&             model,
    const std::filesystem::path&             captures,
    bool                                     stills) {
    using namespace XOS::Nerion;
    using namespace std::chrono_literals;

    /*
     * A second independent lifetime tests model release, drawable retirement and a fresh upload.
     */
    for (int generation = 0; generation < (stills ? 1 : 2); ++generation) {
        auto config                         = options;
        config.title_                       = "Michelle — SambaDance";
        config.width_                       = 480;
        config.height_                      = 400;
        config.renderer_.enable_gpu_timing_ = true;
        DesktopWindow window(config);
        if (config.renderer_.backend_ != Backend::AUTOMATIC &&
            window.Renderer().GetBackend() != config.renderer_.backend_) {
            throw std::runtime_error("Samba presentation selected a different backend");
        }

        AnimationMixer mixer;
        auto           scene = std::make_shared<Scene>();
        auto           camera =
            std::make_shared<PerspectiveCamera>(sample::ConfigureSamba(*scene, mixer, model));
        auto&      character = window.Renderer().CreateSceneView(scene, camera);
        const auto present   = [&] {
            const auto previous = window.GetFrameCount();
            const auto deadline = std::chrono::steady_clock::now() + 8s;
            window.RequestRenderNextFrame();
            while (window.GetFrameCount() == previous && window.GetLastError().empty() &&
                   std::chrono::steady_clock::now() < deadline && window.Pump(20ms)) {
            }
            if (!window.GetLastError().empty()) {
                throw std::runtime_error(window.GetLastError());
            }
            if (window.GetFrameCount() == previous) {
                throw std::runtime_error("Samba drawable did not submit its requested pose");
            }
        };

        /*
         * Fixed poses permit a display-server capture of the actual swapchain. During the
         * hold, dispatch native events without requesting a new animation frame.
         */
        const auto capturePoses = [&] {
            if (!captures.empty()) {
                std::filesystem::create_directories(captures);
            }
            for (int pose = 0; pose < 2; ++pose) {
                mixer.SetTime(0.25 + pose);
                present();
                if (!captures.empty()) {
                    window.Renderer().SavePng(
                        character, captures / ("run-" + std::to_string(generation) +
                                               "-pose-" + std::to_string(pose) + ".png"));
                }
                if (stills) {
                    std::cout << "Samba still " << pose << std::endl;
                    const auto until = std::chrono::steady_clock::now() + 3s;
                    while (std::chrono::steady_clock::now() < until && window.Pump(20ms)) {
                    }
                }
            }
            /*
             * Capture a final control on this window before closing it. The same device,
             * camera and pose isolate the studio contribution from display conversion.
             */
            if (!captures.empty()) {
                scene->environment_intensity_ = 0;
                mixer.SetTime(0.25);
                present();
                window.Renderer().SavePng(
                    character, captures / ("run-" + std::to_string(generation) + "-ibl-off.png"));
            }
        };
        if (stills) {
            capturePoses();
            return;
        }

        /*
         * Warm texture uploads and pipeline creation before sampling. Cross the original clip's
         * loop point, cover the entire dance, and resize while the skeleton is active.
         */
        present();
        static_cast<void>(window.Renderer().TakeGpuFrameTimes());
        constexpr int       kFrames = 1200;
        std::vector<double> intervals;
        intervals.reserve(kFrames);
        auto previous = std::chrono::steady_clock::now();
        for (int frame = 0; frame < kFrames; ++frame) {
            mixer.SetTime(17.5 + frame / 60.0);
            if ((frame == kFrames / 3 && !window.SetSize(400, 300)) ||
                (frame == 2 * kFrames / 3 && !window.SetSize(config.width_, config.height_))) {
                throw std::runtime_error("Samba window could not resize");
            }
            present();
            const auto now = std::chrono::steady_clock::now();
            intervals.push_back(std::chrono::duration<double, std::milli>(now - previous).count());
            previous = now;
        }
        auto gpu = window.Renderer().TakeGpuFrameTimes();
        std::ranges::sort(intervals);
        std::ranges::sort(gpu);
        std::cout << "SambaDance generation=" << generation << " submitted=" << intervals.size()
                  << " driver=" << window.Renderer().GetDriverName()
                  << " submission_interval_ms_p95=" << intervals[intervals.size() * 95 / 100];
        if (!gpu.empty()) {
            std::cout << " gpu_samples=" << gpu.size() << " gpu_ms_p50=" << gpu[gpu.size() / 2];
        }
        std::cout << '\n';
        if (!captures.empty()) {
            capturePoses();
        }
        window.Close();
    }
}
