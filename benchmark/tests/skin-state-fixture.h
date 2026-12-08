/**
 * @file skin-state-fixture.h
 * @brief Export a character pose and the mesh data used to render it.
 */

#ifndef NXR_BENCHMARK_SKIN_STATE_FIXTURE_H
#define NXR_BENCHMARK_SKIN_STATE_FIXTURE_H

#include "../../components/nerion/core/pixel-size.h"

#include <filesystem>

namespace XOS::Nerion {

class Camera;
class Scene;

namespace test {

/**
 * @brief Write a character snapshot for the Three.js pose comparison.
 * @param scene Animated character and its test lighting.
 * @param camera Camera used for the corresponding capture.
 * @param size Pixel dimensions of the corresponding capture.
 * @param path Destination for the topology, binding and deformed vertex data.
 */
void WriteSkinState(
    const Scene& scene, const Camera& camera, PixelSize size, const std::filesystem::path& path);

}  // namespace test
}  // namespace XOS::Nerion

#endif  // NXR_BENCHMARK_SKIN_STATE_FIXTURE_H
