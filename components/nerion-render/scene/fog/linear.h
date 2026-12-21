/**
 * @file linear.h
 * @brief Distance-range fog for a Scene.
 */

#ifndef NXR_RENDER_SCENE_FOG_LINEAR_H
#define NXR_RENDER_SCENE_FOG_LINEAR_H

#include "../../core/color.h"

namespace XOS::Nerion {

/**
 * @brief Assign to Scene::fog_ to smoothly blend surface colors over a depth range.
 */
struct Fog {
    /**
     * @brief Linear RGB contributed at full fog density.
     */
    Color color_{1, 1, 1, 1};

    /**
     * @brief Positive camera-space depth where fog starts, in scene units.
     */
    float near_{1};

    /**
     * @brief Camera-space depth where fog reaches full density. Must exceed near_.
     */
    float far_{1000};
};

}  // namespace XOS::Nerion
#endif
