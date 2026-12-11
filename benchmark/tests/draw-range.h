/**
 * @file draw-range.h
 * @brief Native draw interval tests and performance measurements.
 */

#ifndef NXR_TEST_DRAW_RANGE_H
#define NXR_TEST_DRAW_RANGE_H

#include "nerion/core/image.h"

namespace XOS::Nerion {
class Isolated;
}

namespace XOS::Nerion::test {

/**
 * @brief Compare shared-stream ranges with explicitly shortened mesh, point and shadow geometry.
 * @param renderer Backend under test.
 * @return Linear color sheet for the Three.js draw-range comparison.
 */
[[nodiscard]] Image VerifyDrawRanges(Isolated& renderer);

/**
 * @brief Verify point ranges, spatial culling and the closing edge of sliced native line loops.
 * @param renderer Backend under test.
 */
void VerifyNativePrimitiveRanges(Isolated& renderer);

/**
 * @brief Time repeated frames from a retained point stream with a moving workload interval.
 * @param renderer Backend under test.
 */
void BenchmarkDrawRange(Isolated& renderer);

/**
 * @brief Compare full and automatically culled submissions of one spatially grouped point cloud.
 * @param renderer Device used to time both paths and verify identical output.
 * @return Linear RGBA pixels of the validated sparse frame.
 */
[[nodiscard]] Image BenchmarkPointCulling(Isolated& renderer);

}  // namespace XOS::Nerion::test
#endif
