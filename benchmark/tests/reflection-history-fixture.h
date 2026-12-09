/**
 * @file reflection-history-fixture.h
 * @brief Defines the fixed camera sequence used to verify specular history.
 */

#ifndef NXR_BENCHMARK_REFLECTION_HISTORY_FIXTURE_H
#define NXR_BENCHMARK_REFLECTION_HISTORY_FIXTURE_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {
class Isolated;
struct IsolatedOptions;

namespace test {

/**
 * @brief Compare reduced-resolution reflection with and without temporal reuse.
 * @param renderer Active offscreen renderer with native screen reflections.
 * @return Two images at the same camera pose, assembled side by side.
 */
[[nodiscard]] Image CaptureReflectionHistory(Isolated& renderer);

/**
 * @brief Measure offscreen mirror and rough reflections, including a moving occluder.
 * @param options Native offscreen renderer configuration.
 * @return Screen-only, world fallback, visible source, blocked and partially blocked views.
 */
[[nodiscard]] Image CaptureWorldReflections(const IsolatedOptions& options);

/**
 * @brief Compare world-space diffuse face lighting to equivalent authored emission.
 * @param renderer Active offscreen renderer with native world reflections.
 * @return Screen-only, directly lit and relit views at the same camera pose.
 */
[[nodiscard]] Image CaptureLitWorldReflections(Isolated& renderer);

/**
 * @brief Reject a hard cyan reflection edge in the settled room fixture.
 * @param image The 960×640 room rendered with default shadows and ACES output.
 */
void CheckRoughReflectionRoom(const Image& image);

/**
 * @brief Measure update-to-GPU-completion cost for the high-quality reflection room.
 * @param options Native device to use for the fixed camera and resolution.
 * @param stationary Whether to hold the View constant to accumulate rough directions.
 */
void BenchmarkHighQualityReflectionRoom(const IsolatedOptions& options, bool stationary);

}  // namespace test
}  // namespace XOS::Nerion
#endif
