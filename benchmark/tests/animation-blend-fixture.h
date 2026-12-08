/**
 * @file animation-blend-fixture.h
 * @brief Cross-backend regression for weighted glTF animation and clip transitions.
 */

#ifndef NXR_BENCHMARK_TESTS_ANIMATION_BLEND_FIXTURE_H
#define NXR_BENCHMARK_TESTS_ANIMATION_BLEND_FIXTURE_H

#include "nerion/core/image.h"

#include <array>

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Verify and capture four poses of one skinned, morphed glTF mesh.
 * @param renderer Backend used to render the same scene before, during and after blending.
 * @return Single, weighted, crossfade midpoint, and crossfade end images in that order.
 */
[[nodiscard]] std::array<Image, 4> CaptureAnimationBlend(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
