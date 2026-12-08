/**
 * @file glass-benchmark.h
 * @brief Profile equivalent PBR draw passes with opacity or physical transmission.
 */

#ifndef NXR_BENCHMARK_GLASS_BENCHMARK_H
#define NXR_BENCHMARK_GLASS_BENCHMARK_H

#include "../../components/nerion/isolated-options.h"

namespace XOS::Nerion::test {

/**
 * @brief Report completed-frame latency and diagnostic timings for the matched glass scene.
 * @param options Native backend configuration.
 * @param lighting Whether to include the matched directional and ambient lights.
 */
void BenchmarkGlass(const IsolatedOptions& options, bool lighting);

}  // namespace XOS::Nerion::test
#endif
