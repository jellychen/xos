/**
 * @file indirect-history-fixture.h
 * @brief Measures diffuse-light variance while the camera moves along a fixed pixel grid.
 */

#ifndef NXR_BENCHMARK_INDIRECT_HISTORY_FIXTURE_H
#define NXR_BENCHMARK_INDIRECT_HISTORY_FIXTURE_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Verify history reuse, camera cuts and disocclusion using native offscreen rendering.
 * @param renderer Active offscreen device.
 * @return A side-by-side atlas of the spatial-only and temporal results at the same camera pose.
 */
[[nodiscard]] Image CaptureIndirectHistory(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
