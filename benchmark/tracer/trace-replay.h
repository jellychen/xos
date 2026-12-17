/**
 * @file trace-replay.h
 * @brief Offline comparison settings for frozen scene packets.
 */

#ifndef NXR_BENCHMARK_TRACE_REPLAY_H
#define NXR_BENCHMARK_TRACE_REPLAY_H

#include "../../components/nerion/core/image.h"

#include "../../components/nerion/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion {

class Camera;
class Scene;

namespace test {

/**
 * @brief Use --trace-spp=16 for comparison inputs, adding --trace-cpu for a second CPU run.
 */
struct TraceReplay {
    /**
     * @brief Output prefix without extension for the current packet.
     */
    std::filesystem::path path_;

    /**
     * @brief Fixed sample count. Zero keeps the original raster replay.
     */
    unsigned samples_{};

    /**
     * @brief Lock traversal and integration to the selected adapter for every trial.
     */
    TraceBackend backend_{TraceBackend::AUTO};

    /**
     * @brief With --trace-runs=N, exclude the warmup and time N complete submissions.
     */
    unsigned runs_{};

    /**
     * @brief Suppress indirect bounces in both integrators for a direct-light control.
     */
    bool direct_only_{};

    /**
     * @brief Require final OIDN filtering with first-hit guides on the selected device.
     */
    bool denoise_{};

    /**
     * @brief Render the GLB lighting suite from its original camera instead of packet input.
     */
    bool lighting_{};

    /**
     * @brief Reuse an existing Cycles input export during repeated device comparisons.
     */
    bool skip_export_{};

    /**
     * @brief Render a single frozen camera and validate the complete linear framebuffer.
     * @details Packet counts and unsupported camera or probe features accompany the geometry.
     */
    [[nodiscard]] Image Render(
        const Scene& scene, const Camera& camera, PixelSize size,
        unsigned nodes, unsigned volumes, bool views, bool probe) const;
};

}  // namespace test
}  // namespace XOS::Nerion

#endif  // NXR_BENCHMARK_TRACE_REPLAY_H
