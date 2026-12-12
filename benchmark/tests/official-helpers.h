/**
 * @file official-helpers.h
 * @brief Native r187 mesh, light and grid helper example.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_HELPERS_H
#define NXR_BENCHMARK_OFFICIAL_HELPERS_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the normal and tangent guides on the stock head mesh.
 * @param renderer Backend for the scene.
 * @param path Original LeePerrySmith GLB.
 * @return Top-down sheet with the three official camera poses.
 */
[[nodiscard]] Image CaptureOfficialHelpers(Isolated& renderer, const std::filesystem::path& path);

/**
 * @brief Measure the same guide updates and animated scene without pixel transfer.
 * @param options Renderer selection.
 * @param path Stock GLB file.
 */
void BenchmarkOfficialHelpers(const IsolatedOptions& options, const std::filesystem::path& path);

}  // namespace XOS::Nerion::test
#endif
