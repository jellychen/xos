/**
 * @file webp-fixture.h
 * @brief Cross-backend captures and checks for glTF WebP textures.
 */

#ifndef NXR_BENCHMARK_TESTS_WEBP_FIXTURE_H
#define NXR_BENCHMARK_TESTS_WEBP_FIXTURE_H

#include "nerion/core/image.h"

#include <filesystem>
#include <string_view>

namespace XOS::Nerion {
class Isolated;
}

namespace XOS::Nerion::test {

/**
 * @brief Draw three cards exercising WebP alpha and PBR texture routing.
 * @param renderer Device used for the offscreen draw.
 * @param filename Fixture filename under the model and texture test directory.
 * @return A top-down linear RGBA8 capture.
 */
Image CaptureWebpTextures(Isolated& renderer, std::string_view filename);

/**
 * @brief Check both WebP containers against the same decoded PNG textures.
 * @param renderer Device used for every fixture.
 */
void VerifyWebpTextures(Isolated& renderer);

/**
 * @brief Exercise WebP, Draco, animation and transmission in the Bath Day scene.
 * @param renderer Device used for the offscreen draw.
 * @param path Local Bath Day GLB asset from the Three.js examples.
 * @param seconds Animation pose in seconds.
 * @return A top-down linear RGBA8 capture.
 */
Image CaptureWebpBath(Isolated& renderer, const std::filesystem::path& path, double seconds);

}  // namespace XOS::Nerion::test

#endif
