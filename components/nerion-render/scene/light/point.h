/**
 * @file point.h
 * @brief Local light with configurable attenuation and an inverse-square default.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_POINT_H
#define NXR_RENDER_SCENE_LIGHT_POINT_H

#include "../../core/color.h"
#include "light-shadow.h"
#include "../object-3d.h"

#include <numbers>

namespace XOS::Nerion {

/**
 * @brief Place this light at a scene node position to illuminate nearby objects in all directions.
 */
class PointLight final : public Object3D {
public:

    /**
     * @brief Construct an omnidirectional light.
     * @param tint Linear RGB light color.
     * @param strength Luminous intensity in candela.
     * @param range Cutoff distance. Zero permits any distance.
     * @param decay Distance exponent. Two selects inverse-square attenuation.
     */
    explicit PointLight(
        Color tint     = {1, 1, 1, 1},
        float strength = 1,
        float range    = 0,
        float decay    = 2)
        : color_(tint), intensity_(strength), distance_(range), decay_(decay) {
    }

    /**
     * @brief Return luminous power for the isotropic emission.
     * @return Power in lumens.
     */
    [[nodiscard]] float Power() const noexcept {
        return intensity_ * (4 * std::numbers::pi_v<float>);
    }

    /**
     * @brief Set luminous power by updating the candela intensity.
     * @param lumens Desired emitted luminous power.
     */
    void SetPower(float lumens) noexcept {
        intensity_ = lumens / (4 * std::numbers::pi_v<float>);
    }

    /**
     * @brief Linear RGB light tint.
     */
    Color color_;

    /**
     * @brief Luminous intensity. A zero-energy light can still supply a shadow mask.
     */
    float intensity_;

    /**
     * @brief Distance where illumination reaches zero. Zero permits any distance.
     */
    float distance_;

    /**
     * @brief Finite exponent of distance in the attenuation denominator. Zero keeps a
     * distance-independent intensity inside the optional cutoff.
     */
    float decay_;

    /**
     * @brief Shadow controls shared by the six faces of this light's shadow map.
     */
    LightShadow shadow_;
};

}  // namespace XOS::Nerion
#endif
