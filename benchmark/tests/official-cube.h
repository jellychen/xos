/**
 * @file official-cube.h
 * @brief Capture the stock Three.js r187 textured-cube example with Nerion.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_CUBE_H
#define NXR_BENCHMARK_OFFICIAL_CUBE_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture three animation frames of the stock cube example.
 * @param renderer Native device used for the three rendered frames.
 * @param texture Path to the r187 example's crate.gif.
 * @return RGB comparison sheet ordered from the first frame to later poses.
 */
[[nodiscard]] Image CaptureOfficialCube(Isolated& renderer, const std::filesystem::path& texture);

/**
 * @brief Report scene update through GPU completion for the same frames as the stock page.
 * @param options Native backend configuration for the benchmark.
 * @param texture Path to the r187 example's crate.gif.
 */
void BenchmarkOfficialCube(const IsolatedOptions& options, const std::filesystem::path& texture);

}  // namespace XOS::Nerion::test
#endif
