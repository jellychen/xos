/**
 * @file sun.h
 * @brief Parallel illumination with two camera-fitted shadow cascades.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_SUN_H
#define NXR_RENDER_SCENE_LIGHT_SUN_H

#include "../../core/color.h"
#include "../object-3d.h"
#include "light-shadow.h"

namespace XOS::Nerion {

/**
 * @brief Add parallel illumination whose direction points from its world position to the origin.
 * @details Enable cast_shadow_ and Scene::shadows_enabled_ to fit two shadow cascades to each
 * camera. Set shadow_.far_plane_ to the maximum camera distance that should receive shadows.
 */
class SunLight final : public Object3D {
public:

    /**
     * @brief Create a sun that illuminates down the world Y axis before positioning it.
     * @param color Linear color multiplying incoming illuminance.
     * @param intensity Incident illuminance multiplier.
     */
    explicit SunLight(Color color = {1, 1, 1, 1}, float intensity = 1)
        : color_(color), intensity_(intensity) {
        position_.y_ = 1;
    }

    /**
     * @brief Linear RGB light tint.
     */
    Color color_;

    /**
     * @brief Irradiance multiplier. Zero energy can still provide a shadow mask.
     */
    float intensity_;

    /**
     * @brief Shadow filter and depth controls. The far plane limits receiver distance.
     */
    LightShadow shadow_;
};

}  // namespace XOS::Nerion
#endif
