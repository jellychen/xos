/**
 * @file raycast-tests.h
 * @brief Exercise world and camera-space material ray queries.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_RAYCAST_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_RAYCAST_TESTS_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Probe nearest hits, nested rays, local filtering and live graph edits.
 * @param trace Required backend, with no fallback.
 * @throws std::exception On an incorrect device, result or scene update.
 */
void CheckRaycast(TraceBackend trace);

/**
 * @brief Time sixty live graph changes at 1280 by 720 after warming the device.
 * @param backend Selected raster backend, automatic for Dawn.
 * @param dawn Select native WebGPU rasterization.
 * @param angle Optional library directory for GLES.
 * @param directory Existing output directory for per-frame timings and pipeline counts.
 * @throws std::exception If the device falls back, a graph is stale or a PSO is rebuilt.
 */
void MeasureRaycast(
    Backend                      backend,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory);

/**
 * @brief Export a native linear render and its independently executable Blender packet.
 * @param backend Selected raster device, automatic for tracing and Dawn.
 * @param trace Required path device for traced frames.
 * @param dawn Select native WebGPU rasterization.
 * @param angle Library directory for an optional GLES provider.
 * @param directory Isolated folder for this comparison.
 * @throws std::exception For an unexpected device, missing frame or file error.
 */
void WriteRaycastGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory);

}

#endif
