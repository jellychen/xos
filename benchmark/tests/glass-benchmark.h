/**
 * @file glass-benchmark.h
 * @brief Profile equivalent PBR draw passes with opacity or physical transmission.
 */

#ifndef NXR_BENCHMARK_GLASS_BENCHMARK_H
#define NXR_BENCHMARK_GLASS_BENCHMARK_H

#include "../../components/nerion/isolated-options.h"

namespace XOS::Nerion::test {

/**
 * @brief Report isolated CPU and GPU times for the stock frosted-glass comparison scene.
 * @param options Native backend configuration.
 */
void BenchmarkGlass(const IsolatedOptions& options);

}  // namespace XOS::Nerion::test
#endif
