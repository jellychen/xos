/**
 * @file scatter-tests.h
 * @brief Device captures for direct scattering in a homogeneous medium.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_SCATTER_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_SCATTER_TESTS_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Select the authored closures while retaining the same geometry and camera.
 */
enum class VolumeGrid {
    /**
     * @brief Six HG anisotropies with and without absorption.
     */
    SCATTER,
    /**
     * @brief Five angular models and a multicolor mixture.
     */
    PHASES,
    /**
     * @brief Independent absorption, scattering and emission inputs.
     */
    COEFFICIENTS,
    /**
     * @brief Thermal volumes with independent emission and optional attribute names.
     */
    PRINCIPLED,
};

/**
 * @brief Capture a grid of active volume graphs on one explicitly selected device.
 * @param backend Native raster adapter or automatic for Dawn and path tracing.
 * @param trace Required path device for a path-traced capture.
 * @param dawn Use native WebGPU rasterization.
 * @param angle Optional ANGLE directory for GLES.
 * @param directory Destination for the native frame and the reference scene.
 * @param benchmarkSamples Enable the larger trace benchmark at this sample count, or zero for the
 * audit.
 * @param kind Volume closure family exercised by the grid.
 * @throws std::exception For invalid rendering, stale edits or failed export.
 */
void WriteScatterFrames(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory,
    unsigned                     benchmarkSamples = 0,
    VolumeGrid                   kind             = VolumeGrid::SCATTER);

/**
 * @brief Capture source radiance with no sun at three successive volume depths.
 * @param trace Path device on which to integrate the original grid.
 * @param directory Parent of the three independent Blender input packets and native frames.
 * @throws std::exception On an invalid integration result or failed export.
 */
void WriteEmissionFrames(TraceBackend trace, const std::filesystem::path& directory);

}

#endif
