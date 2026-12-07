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

}  // namespace test
}  // namespace XOS::Nerion

#endif
