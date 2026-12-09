/**
 * @file official-gltf-lamp.h
 * @brief Capture and time the stock r187 anisotropy and iridescence lamp scenes.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_GLTF_LAMP_H
#define NXR_BENCHMARK_OFFICIAL_GLTF_LAMP_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Select the original glTF lamp and its authored camera and lighting.
 */
enum class OfficialGltfLamp {
    /**
     * @brief Barn lamp with clearcoat, metal anisotropy, emissive filament and glass.
     */
    ANISOTROPY,
    /**
     * @brief Floor lamp with thin-film iridescence and transmissive glass.
     */
    IRIDESCENCE,
};

/**
 * @brief Capture the original GLB and HDR sky from three deterministic orbit positions.
 * @param renderer Device used for the comparison image.
 * @param lamp Stock fixture to capture.
 * @param examples Path to the Three.js r187 examples directory.
 * @return Top-down comparison sheet at the official reference resolution.
 */
[[nodiscard]] Image CaptureOfficialGltfLamp(
    Isolated&                    renderer,
    OfficialGltfLamp             lamp,
    const std::filesystem::path& examples);

/**
 * @brief Measure stock lamp orbit updates through GPU completion after resource warmup.
 * @param options Native renderer configuration for the benchmark.
 * @param lamp Stock fixture to measure.
 * @param examples Path to the Three.js r187 examples directory.
 */
void BenchmarkOfficialGltfLamp(
    const IsolatedOptions&       options,
    OfficialGltfLamp             lamp,
    const std::filesystem::path& examples);

}  // namespace XOS::Nerion::test
#endif
