/**
 * @file bevel-tests.h
 * @brief Exercise connected Bevel normals in the path and raster material pipelines.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_BEVEL_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_BEVEL_TESTS_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Check sampling limits, signed components and geometry reuse under material edits.
 * @param trace Required path device.
 * @throws std::exception For a device failure, stale graph or incorrect shading result.
 */
void CheckBevel(TraceBackend trace);

/**
 * @brief Alternate complete replacements and parameter updates on 128 normal graphs.
 * @param backend Required raster backend, automatic for Dawn.
 * @param dawn Select native WebGPU.
 * @param angle Optional GLES library directory.
 * @param directory Existing folder for the timing report and control readbacks.
 * @throws std::exception On invalid shading, stale programs or pipeline churn.
 */
void MeasureBevel(
    Backend                      backend,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory);

/**
 * @brief Capture a twelve-panel scene with linked normal and radius inputs.
 * @param backend Requested raster backend, automatic for paths and Dawn.
 * @param trace Path backend used for a transport capture.
 * @param dawn Request native WebGPU rasterization.
 * @param angle Optional GLES runtime directory.
 * @param directory Existing folder receiving the scene packet and frame.
 * @throws std::exception On an invalid device, missing frame or failed write.
 */
void WriteBevelGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory);

}

#endif
