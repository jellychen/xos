/**
 * @file material-variants-fixture.h
 * @brief Render authored glTF material choices and verify switching through ModelAsset.
 */

#ifndef NXR_BENCHMARK_TESTS_MATERIAL_VARIANTS_FIXTURE_H
#define NXR_BENCHMARK_TESTS_MATERIAL_VARIANTS_FIXTURE_H

#include "nerion/core/image.h"

#include <array>

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Render the base material and each named alternative from the fixture.
 * @param renderer Backend used to render with the common camera and clear color.
 * @param binary Open the same fixture in its GLB container when true.
 * @return Base, Glaze, Ink, and Archive RGBA images in authored order.
 */
[[nodiscard]] std::array<Image, 4> CaptureGltfMaterialVariants(Isolated& renderer, bool binary);

/**
 * @brief Verify material mapping, fallback, reset, and glTF/GLB pixel equivalence.
 * @param renderer Backend used to render and read both imported scenes.
 */
void VerifyGltfMaterialVariants(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
