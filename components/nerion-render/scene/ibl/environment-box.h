/**
 * @file environment-box.h
 * @brief World-space room bounds for a local specular environment.
 */

#ifndef NXR_RENDER_SCENE_IBL_ENVIRONMENT_BOX_H
#define NXR_RENDER_SCENE_IBL_ENVIRONMENT_BOX_H

#include "../../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Configure box-projected reflections with Scene::SetEnvironmentBox().
 * @details Use the same capture origin as the cubemap and align the bounds with the walls
 * represented by the capture. Receivers inside the box sample reflection from its boundary.
 */
struct EnvironmentBox {
    /**
     * @brief Minimum world coordinate of the box on each axis.
     */
    Vec3 minimum_;

    /**
     * @brief Maximum world coordinate of the box on each axis.
     */
    Vec3 maximum_;

    /**
     * @brief World-space position from which the environment was captured, inside the box.
     */
    Vec3 capture_position_;
};

}  // namespace XOS::Nerion
#endif
