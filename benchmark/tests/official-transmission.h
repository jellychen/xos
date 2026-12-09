/**
 * @file official-transmission.h
 * @brief Native counterparts of the Three.js r187 glass scenes under Ultra HDR lighting.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_TRANSMISSION_H
#define NXR_BENCHMARK_OFFICIAL_TRANSMISSION_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Capture the glass sphere with stock optics and two deterministic GUI settings.
 * @param renderer Device used to render and read back the selected frames.
 * @param panorama Path to the stock Royal Esplanade Ultra HDR image.
 * @return Top-down comparison sheet at the official reference resolution.
 */
[[nodiscard]] Image CaptureOfficialTransmission(
    Isolated&                    renderer,
    const std::filesystem::path& panorama);

/**
 * @brief Measure the same changes through GPU completion after shader and resource warmup.
 * @param options Native rendering backend and driver configuration.
 * @param panorama Path to the stock Royal Esplanade Ultra HDR image.
 */
void BenchmarkOfficialTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& panorama);

/**
 * @brief Capture the animated stock glTF dish at three fixed camera and clip times.
 * @param renderer Device used to render and read back the selected frames.
 * @param examples Directory containing the stock Three.js model and panorama.
 * @return Top-down comparison sheet at the official reference resolution.
 */
[[nodiscard]] Image CaptureOfficialGltfTransmission(
    Isolated&                    renderer,
    const std::filesystem::path& examples);

/**
 * @brief Measure the same glTF animation and orbit through GPU completion.
 * @param options Native rendering backend and driver configuration.
 * @param examples Directory containing the stock Three.js model and panorama.
 */
void BenchmarkOfficialGltfTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& examples);

/**
 * @brief Report how the animated dish divides Vulkan time between its two rasters.
 * @param options Native Vulkan backend and driver configuration.
 * @param examples Directory containing the stock Three.js model and panorama.
 */
void ProfileOfficialGltfTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& examples);

/**
 * @brief Report GPU intervals around both transmission captures of the glass sphere.
 * @param options Native Vulkan backend and driver configuration.
 * @param panorama Path to the stock Royal Esplanade Ultra HDR image.
 * @throws std::invalid_argument If the requested backend is not Vulkan.
 */
void ProfileOfficialTransmission(
    const IsolatedOptions&       options,
    const std::filesystem::path& panorama);

}  // namespace XOS::Nerion::test
#endif
