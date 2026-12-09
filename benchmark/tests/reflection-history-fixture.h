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
 * @return Screen-only, world fallback, visible source and blocked captures in matching rows.
 */
[[nodiscard]] Image CaptureWorldReflections(const IsolatedOptions& options);

}  // namespace test
}  // namespace XOS::Nerion
#endif
