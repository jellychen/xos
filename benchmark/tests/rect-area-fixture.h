/**
 * @file rect-area-fixture.h
 * @brief Compare rectangular PBR emitters with Three.js r187.
 */

#ifndef NXR_BENCHMARK_RECT_AREA_FIXTURE_H
#define NXR_BENCHMARK_RECT_AREA_FIXTURE_H

#include "../../components/nerion/core/image.h"

namespace XOS::Nerion {

class Isolated;

namespace test {

/**
 * @brief Verify rectangular-emitter controls and render four lighting responses.
 * @param renderer Native backend used for offscreen draws.
 * @return Linear reference containing diffuse, metallic, coated and Phong surfaces.
 */
[[nodiscard]] Image CaptureRectAreaLights(Isolated& renderer);

}  // namespace test
}  // namespace XOS::Nerion
#endif
