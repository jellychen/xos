/**
 * @file normal-tangent-fixture.h
 * @brief Capture Khronos glTF normal map assets with and without authored tangents.
 */

#ifndef NXR_BENCHMARK_TESTS_NORMAL_TANGENT_FIXTURE_H
#define NXR_BENCHMARK_TESTS_NORMAL_TANGENT_FIXTURE_H

#include "nerion/core/image.h"

#include <filesystem>

namespace XOS::Nerion {
class Isolated;

namespace test {

/**
 * @brief Capture the original normal, occlusion, and metallic-roughness textures under fixed light.
 * @param renderer Backend used for the offscreen capture.
 * @param filename Local NormalTangentTest or NormalTangentMirrorTest GLB file.
 * @param back True to inspect the back of the double-sided model.
 * @param environment True for the horizon environment, false for the two directional lights.
 * @return Linear RGBA8 image in top-down scanline order.
 */
[[nodiscard]] Image CaptureNormalTangent(
    Isolated&                    renderer,
    const std::filesystem::path& filename,
    bool                         back,
    bool                         environment);

}  // namespace test
}  // namespace XOS::Nerion

#endif
