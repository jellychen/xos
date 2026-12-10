/**
 * @file avif-fixture.h
 * @brief Verify AVIF image loading and capture the Three.js Forest House scene.
 */

#ifndef NXR_BENCHMARK_TESTS_AVIF_FIXTURE_H
#define NXR_BENCHMARK_TESTS_AVIF_FIXTURE_H

#include "nerion/core/image.h"

#include <filesystem>

namespace XOS::Nerion {
class Isolated;
struct IsolatedOptions;

namespace test {

/**
 * @brief Check AVIF range conversion, alpha, orientation, glTF image sources, and invalid data.
 */
void VerifyAvifTextures();

/**
 * @brief Render the original Forest House materials from the reference camera.
 * @param renderer Device used for the offscreen scene and readback.
 * @param path Local GLB containing the sample's Draco meshes and AVIF textures.
 * @return Image with a linear RGB background and the original transparent foliage.
 */
[[nodiscard]] Image CaptureAvifForest(Isolated& renderer, const std::filesystem::path& path);

/**
 * @brief Capture the stock Forest House page under three reproducible camera poses.
 * @param renderer Native device producing the RGB comparison sheet.
 * @param path Original forest_house.glb from the official r187 repository.
 * @return Three 640×432 poses in top-down order.
 */
[[nodiscard]] Image CaptureOfficialForest(Isolated& renderer, const std::filesystem::path& path);

/**
 * @brief Measure camera update through GPU completion for the stock Forest House.
 * @param options Backend and device configuration matching the capture.
 * @param path Original forest_house.glb, loaded before the warmup.
 */
void BenchmarkOfficialForest(const IsolatedOptions& options, const std::filesystem::path& path);

}  // namespace test
}  // namespace XOS::Nerion

#endif
