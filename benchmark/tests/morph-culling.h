/**
 * @file morph-culling.h
 * @brief Regression and throughput fixtures for camera culling of animated triangles.
 */

#ifndef NXR_TEST_MORPH_CULLING_H
#define NXR_TEST_MORPH_CULLING_H

#include "nerion/core/image.h"

namespace XOS::Nerion {
class Isolated;
struct IsolatedOptions;
}

namespace XOS::Nerion::test {

/**
 * @brief Check deformed placements, grouped materials, coverage and shadow retention.
 * @param renderer Backend used to verify exact pixels with camera culling enabled and disabled.
 */
void VerifyMorphCulling(Isolated& renderer);

/**
 * @brief Measure a sparse instanced morph workload matched to the pinned Three.js fixture.
 * @param renderer Backend used to measure planning and complete offscreen rendering.
 * @return Validated capture with camera culling enabled.
 */
[[nodiscard]] Image BenchmarkMorphCulling(Isolated& renderer);

/**
 * @brief Time 12,000 visible lit instances sharing one active Morph target.
 * @param renderer Device rendering the dense placement grid.
 * @return Verified capture in linear color.
 */
[[nodiscard]] Image BenchmarkDenseMorphs(Isolated& renderer);

/**
 * @brief Split the dense benchmark across compositor, encoder, GPU render and readback timings.
 * @param options Backend and EGL settings selected by the caller.
 * @return Verified capture in linear color.
 */
[[nodiscard]] Image ProfileDenseMorphs(const IsolatedOptions& options);

}  // namespace XOS::Nerion::test
#endif
