/**
 * @file world-line-benchmark.h
 * @brief Compare visible-range submission and full redraws on the same world-width line scene.
 */

#ifndef NXR_BENCHMARK_TESTS_WORLD_LINE_BENCHMARK_H
#define NXR_BENCHMARK_TESTS_WORLD_LINE_BENCHMARK_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {

struct IsolatedOptions;

namespace test {

/**
 * @brief Measure CPU work, GPU render time and synchronous completion with matching pixels.
 * @param options Native backend and optional ANGLE library path.
 * @param bands Number of View-width regions occupied by the same one million lines.
 * @return Exact color image from the optimized submission.
 */
[[nodiscard]] Image BenchmarkWorldLines(const IsolatedOptions& options, unsigned bands);

}  // namespace test
}  // namespace XOS::Nerion
#endif
