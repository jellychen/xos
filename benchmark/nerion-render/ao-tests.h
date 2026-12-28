/**
 * @file ao-tests.h
 * @brief Check ambient occlusion on analytic blockers and export reference packets.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_AO_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_AO_TESTS_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Probe the visibility of a parallel plane and verify live edits on retained geometry.
 * @param trace Path device required for all captures.
 * @throws std::exception On a backend mismatch, incorrect visibility or stale graph.
 */
void CheckAmbientOcclusion(TraceBackend trace);

/**
 * @brief Capture a grid of runtime occlusion graphs for an independent Blender comparison.
 * @param backend Raster backend, automatic for tracing or Dawn.
 * @param trace Path backend used when no raster backend is selected.
 * @param dawn Select native WebGPU rasterization.
 * @param angle Optional directory with GLES libraries.
 * @param directory Private directory for scene data, native image and edit timings.
 * @param samples Positive for five warm path trials at 512 by 384, zero for the image audit.
 * @param preview Select 960 by 720 for a separate real-time resolution comparison.
 * @throws std::exception For device or graph failures and incomplete output.
 */
void WriteOcclusionGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory,
    unsigned                     samples = 0,
    bool                         preview = false);

}

#endif
