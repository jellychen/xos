/**
 * @file official-camera-array.h
 * @brief Native equivalent of the r187 camera array example.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_CAMERA_ARRAY_H
#define NXR_BENCHMARK_OFFICIAL_CAMERA_ARRAY_H

#include "../../components/nerion/isolated.h"

namespace XOS::Nerion::test {

/**
 * @brief Render the rotating cylinder from all 36 original camera positions.
 * @param renderer Device receiving the full camera group.
 * @return Three frames with the same viewport placement as the WebGL canvas.
 */
[[nodiscard]] Image CaptureOfficialCameraArray(Isolated& renderer);

/**
 * @brief Measure the complete view group through device completion.
 * @param options Backend under test.
 */
void BenchmarkOfficialCameraArray(const IsolatedOptions& options);

}  // namespace XOS::Nerion::test
#endif
