/**
 * @file volume-tests.h
 * @brief Check the transport of homogeneous volume closures.
 */

#ifndef NXR_BENCHMARK_NERION_RENDER_VOLUME_TESTS_H
#define NXR_BENCHMARK_NERION_RENDER_VOLUME_TESTS_H

#include "../../components/nerion-render/tracer/trace-backend.h"

#include <filesystem>

namespace XOS::Nerion::Test {

/**
 * @brief Capture signed volume emission and ordinary Blackbody at matching temperatures.
 * @param folder Destination for the calibration and independent test samples.
 * @throws std::exception If graph compilation or writing the capture fails.
 */
void WriteVolumeSpectrum(const std::filesystem::path& folder);

/**
 * @brief Verify immutable medium edits, invisible boundaries, shadow rays and optical tint.
 * @param backend Explicit host or device integrator without a fallback.
 * @throws std::runtime_error If a graph, ray interval or device invariant fails.
 */
void CheckVolumeTransport(TraceBackend backend);

}

#endif
