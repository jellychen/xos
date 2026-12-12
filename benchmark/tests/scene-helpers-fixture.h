/**
 * @file scene-helpers-fixture.h
 * @brief Structural and rendered checks for scene guides and multi-camera views.
 */

#ifndef NXR_BENCHMARK_SCENE_HELPERS_FIXTURE_H
#define NXR_BENCHMARK_SCENE_HELPERS_FIXTURE_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {
class Isolated;

namespace test {

/**
 * @brief Exercise helper updates, eye separation and independent viewports.
 * @param renderer Backend under test.
 * @return The color guide scene after all checks pass.
 */
[[nodiscard]] Image CaptureSceneHelpers(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
