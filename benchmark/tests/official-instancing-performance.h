/**
 * @file official-instancing-performance.h
 * @brief Capture and time the stock Three.js instancing performance example.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_INSTANCING_PERFORMANCE_H
#define NXR_BENCHMARK_OFFICIAL_INSTANCING_PERFORMANCE_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the default 1,000-instance workload at the shared camera ticks.
 * @param renderer Native device used for the offscreen captures.
 * @param asset Path to the pinned Suzanne BufferGeometry asset.
 * @return A vertical strip of the three reference poses.
 */
[[nodiscard]] Image CaptureOfficialInstancingPerformance(
    Isolated& renderer, const std::filesystem::path& asset);

/**
 * @brief Time the same camera orbit through GPU completion, with no pixel readback.
 * @param options Native backend configuration.
 * @param asset Path to the pinned Suzanne BufferGeometry asset, loaded before timing.
 */
void BenchmarkOfficialInstancingPerformance(
    const IsolatedOptions& options, const std::filesystem::path& asset);

}  // namespace XOS::Nerion::test
#endif
