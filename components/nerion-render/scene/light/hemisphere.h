/**
 * @file hemisphere.h
 * @brief Directional indirect light with separate sky and ground colors.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_HEMISPHERE_H
#define NXR_RENDER_SCENE_LIGHT_HEMISPHERE_H

#include "../../core/color.h"
#include "../object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Add to a Scene to light surfaces facing the sky and ground differently.
 * @details The normalized world position points toward the sky color. A light at the world
 * origin contributes the mean of both colors. Hemisphere irradiation is independent of distance.
 */
class HemisphereLight final : public Object3D {
public:

    /**
     * @brief Construct a hemisphere centered on the positive Y direction.
     * @param sky Linear RGB irradiance for surfaces facing the light's position.
     * @param ground Linear RGB irradiance for surfaces facing away from its position.
     * @param intensity Multiplier applied to both colors. Zero disables the light.
     */
    explicit HemisphereLight(
        Color sky       = {1, 1, 1, 1},
        Color ground    = {1, 1, 1, 1},
        float intensity = 1)
        : color_(sky), ground_color_(ground), intensity_(intensity) {
        position_.y_ = 1;
    }

    /**
     * @brief Sky irradiance in linear RGB.
     */
    Color color_;

    /**
     * @brief Ground irradiance in linear RGB.
     */
    Color ground_color_;

    /**
     * @brief Irradiance multiplier common to sky and ground.
     */
    float intensity_;
};

}  // namespace XOS::Nerion
#endif
