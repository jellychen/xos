/**
 * @file portal-grid.h
 * @brief Capture runtime portal graphs for direct Cycles and EEVEE comparisons.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_PORTAL_GRID_H
#define NXR_BENCHMARK_NERION_RENDER_PORTAL_GRID_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Render a sixteen-mesh scene and export its frozen graph records.
 * @param backend Raster backend, automatic for path tracing or Dawn.
 * @param trace Path tracer required for this capture.
 * @param dawn Select native WebGPU rasterization.
 * @param angle Optional directory of GLES libraries.
 * @param directory Capture destination.
 * @param samples Nonzero for a 640 by 360 timed trace, zero for an audit.
 * @param interior Aim the two converging ray bundles inside the triangles for a paired control.
 * @throws std::exception If an edit, renderer or output file fails.
 */
void WritePortalGrid(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& directory,
    unsigned                     samples,
    bool                         interior = false);

}

#endif
