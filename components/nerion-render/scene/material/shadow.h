/**
 * @file shadow.h
 * @brief Transparent surface tinted only where scene lights are occluded.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_SHADOW_H
#define NXR_RENDER_SCENE_MATERIAL_SHADOW_H

#include "basic.h"
#include "shadow-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Place shadows over an existing background or a lower View.
 * @details Assign this material to a Mesh, enable receive_shadow_ on that mesh, and enable
 * casting on a light and its occluders. color_ supplies the linear tint and opacity_ scales
 * the mask. Light color and intensity do not tint or scale the received shadow.
 */
struct ShadowMaterial : MeshBasicMaterial, ShadowParameters {
    /**
     * @brief Make a black receiver with blending and depth writes enabled by default.
     */
    ShadowMaterial()
        : MeshBasicMaterial{
              {0, 0, 0, 1},
              {},
              1.0f,
              true
    } {
    }
};

}  // namespace XOS::Nerion
#endif
