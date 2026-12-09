/**
 * @file official-gltf-room.h
 * @brief Replay the r187 dispersion and sheen models under their authored room lighting.
 */

#ifndef NXR_BENCHMARK_OFFICIAL_GLTF_ROOM_H
#define NXR_BENCHMARK_OFFICIAL_GLTF_ROOM_H

#include "../../components/nerion/isolated.h"

#include <filesystem>

namespace XOS::Nerion::test {

/**
 * @brief Select the stock model, camera and output curve that use RoomEnvironment.
 */
enum class OfficialGltfRoom {
    /**
     * @brief Glass samples over the checkerboard with varying IOR and dispersion.
     */
    DISPERSION,
    /**
     * @brief Upholstered chair with the stock glTF sheen material.
     */
    SHEEN,
};

/**
 * @brief Capture three fixed orbit poses using the original model and lighting.
 * @param renderer Device used to build the room probe and render the model.
 * @param sample Original r187 example to capture.
 * @param examples Directory containing the Three.js r187 examples assets.
 * @return Vertically stacked image at the browser canvas dimensions.
 */
[[nodiscard]] Image CaptureOfficialGltfRoom(
    Isolated&                    renderer,
    OfficialGltfRoom             sample,
    const std::filesystem::path& examples);

/**
 * @brief Time the same orbit through GPU completion, excluding room setup and readback.
 * @param options Native device selection and configuration.
 * @param sample Original r187 example to measure.
 * @param examples Directory containing the Three.js r187 examples assets.
 */
void BenchmarkOfficialGltfRoom(
    const IsolatedOptions&       options,
    OfficialGltfRoom             sample,
    const std::filesystem::path& examples);

/**
 * @brief Timestamp the opaque capture, backdrop preparation and display raster on Vulkan.
 * @param options Native backend and driver configuration.
 * @param examples Directory containing the Three.js r187 examples assets.
 * @throws std::invalid_argument If the selected backend does not expose this profiling mode.
 */
void ProfileOfficialGltfDispersion(
    const IsolatedOptions&       options,
    const std::filesystem::path& examples);

}  // namespace XOS::Nerion::test
#endif
