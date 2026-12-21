/**
 * @file exp2.h
 * @brief Exponential-squared fog for a Scene.
 */

#ifndef NXR_RENDER_SCENE_FOG_EXP2_H
#define NXR_RENDER_SCENE_FOG_EXP2_H

#include "../../core/color.h"

namespace XOS::Nerion {

/**
 * @brief Assign to Scene::fog_ for attenuation proportional to the square of camera depth.
 */
struct FogExp2 {
    /**
     * @brief Linear RGB approached at large camera-space depths.
     */
    Color color_{1, 1, 1, 1};

    /**
     * @brief Nonnegative reciprocal scene distance that controls falloff. Zero disables fog.
     */
    float density_{0.00025f};
};

}  // namespace XOS::Nerion
#endif
