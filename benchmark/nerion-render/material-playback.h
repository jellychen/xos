/**
 * @file material-playback.h
 * @brief Measure alternating graph edits and replacements on an explicit raster device.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_MATERIAL_PLAYBACK_H
#define NXR_BENCHMARK_NERION_RENDER_MATERIAL_PLAYBACK_H

#include "../../components/nerion-render/render.h"
#include "../../common/json/nlohmann/json.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <stdexcept>

namespace XOS::Nerion::Test {

/**
 * @brief Run a synchronous 720p workload without accepting backend fallback.
 * @param backend Required device or automatic for Dawn.
 * @param dawn Select native WebGPU.
 * @param angle Optional GLES library directory.
 * @param play Workload borrowing the renderer until the callback returns.
 * @throws std::exception For a device or workload failure.
 */
void WithPlaybackRenderer(Backend backend, bool dawn, const char* angle, const auto& play) {
    if (dawn) {
#if defined(NXR_RENDER_HAS_DAWN)
        WebGpuRenderer renderer{1280, 720, 1};
        play(renderer);
#else
        throw std::runtime_error("Native WebGPU disabled");
#endif
    } else {
        if (backend == Backend::AUTOMATIC) {
            throw std::invalid_argument("Expected an explicit material preview backend");
        }
        RealtimeRenderer renderer{
            1280, 720, {.backend_ = backend, .angle_library_directory_ = angle}
        };
        if (renderer.GetBackend() != backend) {
            throw std::runtime_error("Unexpected material timing device");
        }
        play(renderer);
    }
}

/**
 * @brief Measure publication and GPU completion, excluding control readbacks.
 * @param renderer Explicit device in linear output mode.
 * @param scene Test geometry with an editable material.
 * @param camera View used by both the control and all measured frames.
 * @param initial Expected image after the last edit.
 * @param builds Pipeline build count immediately after the initial draw.
 * @param edit Publish a fresh pool on even steps and edit the original on odd steps.
 * @param directory Existing folder receiving playback.json.
 * @throws std::exception On failed restoration, pipeline rebuild or output error.
 */
void MeasureMaterialPlayback(
    auto&                        renderer,
    Scene&                       scene,
    OrthographicCamera&          camera,
    const auto&                  initial,
    const auto                   builds,
    const auto&                  edit,
    const std::filesystem::path& directory) {
    for (unsigned i = 0; i < 12; ++i) {
        edit(i);
        renderer.RenderOffscreenAndWait(scene, camera);
    }
    using Clock = std::chrono::steady_clock;
    std::array<double, 60> frames{};
    for (unsigned i = 0; i < frames.size(); ++i) {
        const auto start = Clock::now();
        edit(i);
        renderer.RenderOffscreenAndWait(scene, camera);
        frames[i] = std::chrono::duration<double>(Clock::now() - start).count();
    }
    const auto final = renderer.RenderToImage(scene, camera);
    if (final.pixels_ != initial.pixels_ || renderer.ForwardPipelineBuildCount() != builds) {
        throw std::runtime_error("Material playback output or PSO mismatch");
    }
    /*
     * Use nearest-rank P95 and retain the unsorted series for later analysis.
     */
    auto sorted = frames;
    std::ranges::sort(sorted);
    const auto    total = std::accumulate(frames.begin(), frames.end(), 0.);
    std::ofstream log;
    log.exceptions(std::ios::failbit | std::ios::badbit);
    log.open(directory / "playback.json");
    log << nlohmann::json{
        {       "width",                  1280},
        {      "height",                   720},
        {      "frames",                frames},
        {     "meanFPS", frames.size() / total},
        {       "p95ms",     1000 * sorted[56]},
        {  "initialPso",                builds},
        {    "rebuilds",                     0},
        {"replacements",                    30},
        {       "edits",                    30}
    };
    log.close();
}

}  // namespace XOS::Nerion::Test

#endif
