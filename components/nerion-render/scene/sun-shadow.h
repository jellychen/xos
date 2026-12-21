/**
 * @file sun-shadow.h
 * @brief Fit adjacent light-space projections to slices of a view camera.
 */

#ifndef NXR_RENDER_SCENE_SUN_SHADOW_H
#define NXR_RENDER_SCENE_SUN_SHADOW_H

#include "../core/matrix.h"

namespace XOS::Nerion {
class Camera;
struct LightShadow;
}

namespace XOS::Nerion::Detail {

struct ShadowPlan;

/**
 * @brief Write two snapped shadow projections and their overlapping receiver intervals.
 * @param plan Atlas with two consecutive faces already reserved.
 * @param first Index of the near cascade's face.
 * @param camera View camera that receives the sun shadows.
 * @param aspect Physical width divided by height of the camera projection.
 * @param worldToView Camera's world-to-eye matrix before projection.
 * @param direction Unit world-space vector toward the sun.
 * @param shadow Controls including the shadow near plane and filter radius.
 * @param farDepth Maximum view-space receiver depth, greater than the camera's near plane.
 * @throws std::invalid_argument If a fitted slice cannot produce finite float32 transforms.
 */
void FitSunShadow(
    ShadowPlan&        plan,
    unsigned           first,
    const Camera&      camera,
    float              aspect,
    const Matrix&      worldToView,
    const glm::vec3&   direction,
    const LightShadow& shadow,
    double             farDepth);

}  // namespace XOS::Nerion::Detail
#endif
