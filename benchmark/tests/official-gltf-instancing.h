/**
 * @file official-gltf-instancing.h
 * @brief Compare the original HDR-lit glTF helmet placements.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_GLTF_INSTANCING_H
#define NXR_BENCHMARK_OFFICIAL_GLTF_INSTANCING_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the original glTF instancing sample at three prescribed camera angles.
 * @param renderer Backend used for rendering and readback.
 * @param examples Official r187 examples directory containing the model and panorama.
 * @return Top-down comparison sheet.
 */
[[nodiscard]] Image CaptureOfficialGltfInstancing(
    Isolated& renderer, const std::filesystem::path& examples);

/**
 * @brief Measure each official camera update through GPU completion.
 * @param options Backend used for the timing run.
 * @param examples Official r187 examples directory.
 */
void BenchmarkOfficialGltfInstancing(
    const IsolatedOptions& options, const std::filesystem::path& examples);

}  // namespace XOS::Nerion::test

#endif
