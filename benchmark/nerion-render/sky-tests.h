/**
 * @file sky-tests.h
 * @brief Daylight radiance and runtime material edit checks.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_SKY_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_SKY_TESTS_H

#include "../../components/nerion-render/adapter/backend/backend.h"
#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Time whole world publication and the unchanged-sky lookup independently.
 * @param atlas Optional binary file for the direct sky's complete filtered atlases.
 * @throws std::ios_base::failure On a failed atlas capture.
 * @throws std::runtime_error On a stale sky, discarded cache or mismatched filtered color.
 */
void MeasureDaylightWorld(const std::filesystem::path& atlas);

/**
 * @brief Compare analytic and filtered skies, then edit a shared world and surface node.
 * @throws std::runtime_error If the fitted spectrum, coordinate frame or snapshot lifetime changes.
 */
void CheckDaylight();

/**
 * @brief Exercise live Preetham parameter edits and Generated rewiring on one renderer.
 * @param backend Native real-time adapter, or automatic for Dawn or a trace device.
 * @param trace Required path tracer when no real-time driver is selected.
 * @param dawn Use the native WebGPU adapter for real-time frames.
 * @param angle Optional GLES library directory.
 * @param frames Optional file for three top-down frames in native linear precision.
 * @throws std::runtime_error On bad pixels, stale bindings or redundant pipeline work.
 */
void CheckDaylightPlayback(
    Backend                      backend,
    TraceBackend                 trace,
    bool                         dawn,
    const char*                  angle,
    const std::filesystem::path& frames);

}  // namespace XOS::Nerion::Test

#endif
