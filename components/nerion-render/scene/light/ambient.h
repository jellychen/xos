/**
 * @file ambient.h
 * @brief Uniform indirect illumination for a scene.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_AMBIENT_H
#define NXR_RENDER_SCENE_LIGHT_AMBIENT_H

#include "../../core/color.h"
#include "../object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Add this light to supply the same indirect irradiance to all lit surfaces.
 */
class AmbientLight final : public Object3D {
public:

    /**
     * @brief Set linear RGB illumination and an intensity multiplier.
     */
    explicit AmbientLight(Color tint = {1, 1, 1, 1}, float strength = 1)
        : color_(tint), intensity_(strength) {
    }

    /**
     * @brief Linear RGB illumination.
     */
    Color color_;

    /**
     * @brief Irradiance multiplier. Zero disables this light.
     */
    float intensity_;
};

}  // namespace XOS::Nerion
#endif
