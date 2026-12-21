/**
 * @file pose.h
 * @brief World-space eye and orientation used by camera consumers.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_POSE_H
#define NXR_RENDER_SCENE_CAMERA_POSE_H

#include "../../core/vec3.h"

namespace XOS::Nerion {

/**
 * @brief Evaluate a Camera once per View and reuse its eye and orientation across a pass.
 */
struct CameraPose {
    /**
     * @brief World-space eye in scene units.
     */
    Vec3 eye_;

    /**
     * @brief Vector from the eye to the target before normalization.
     */
    Vec3 forward_;

    /**
     * @brief World-space up reference. It includes roll when mounted on a scene node.
     */
    Vec3 up_;
};

}  // namespace XOS::Nerion
#endif
