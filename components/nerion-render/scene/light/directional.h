/**
 * @file directional.h
 * @brief Distant light that illuminates every point along parallel rays.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_DIRECTIONAL_H
#define NXR_RENDER_SCENE_LIGHT_DIRECTIONAL_H

#include "../../core/color.h"
#include "light-shadow.h"
#include "../object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Add to a Scene and set position and target to aim a parallel light.
 */
class DirectionalLight final : public Object3D {
public:

    /**
     * @brief Set the light's linear RGB color and incident intensity.
     */
    explicit DirectionalLight(Color tint = {1, 1, 1, 1}, float strength = 1)
        : color_(tint), intensity_(strength) {
        position_.y_ = 1;
    }

    /**
     * @brief Target point in the coordinate system of the light's parent.
     */
    Vec3 target_;

    /**
     * @brief Linear RGB light tint.
     */
    Color color_;

    /**
     * @brief Irradiance multiplier. A zero-energy light can still supply a shadow mask.
     */
    float intensity_;

    /**
     * @brief Half-width and half-height of the orthographic shadow camera in world units.
     */
    float shadow_extent_{5.0f};

    /**
     * @brief Angular radius of the light in radians. A positive angle widens the penumbra
     *        with distance from the blocker. Use shadow.radius to cap the width in texels.
     */
    float shadow_source_angle_{};

    /**
     * @brief Shadow controls used when the scene and this light enable shadows.
     */
    LightShadow shadow_;
};

}  // namespace XOS::Nerion
#endif
