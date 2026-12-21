/**
 * @file spot.h
 * @brief Local light with a directed cone and configurable distance attenuation.
 */

#ifndef NXR_RENDER_SCENE_LIGHT_SPOT_H
#define NXR_RENDER_SCENE_LIGHT_SPOT_H

#include "../../core/color.h"
#include "light-shadow.h"
#include "../object-3d.h"

#include <numbers>

namespace XOS::Nerion {

/**
 * @brief Set position and target, then add this light to a scene to illuminate a cone.
 */
class SpotLight final : public Object3D {
public:

    /**
     * @brief Construct a spotlight aimed along its negative local Y axis.
     * @param tint Linear RGB tint.
     * @param strength Luminous intensity in candela.
     * @param range Cutoff distance. Zero permits any distance.
     * @param angle Half-angle in radians.
     * @param penumbra Soft fraction of the beam, in [0, 1].
     * @param decay Distance exponent. Two selects inverse-square attenuation.
     */
    explicit SpotLight(
        Color tint     = {1, 1, 1, 1},
        float strength = 1,
        float range    = 0,
        float angle    = std::numbers::pi_v<float> / 3,
        float penumbra = 0,
        float decay    = 2)
        : color_(tint),
          intensity_(strength),
          distance_(range),
          angle_(angle),
          penumbra_(penumbra),
          decay_(decay) {
        position_.y_ = 1;
    }

    /**
     * @brief Return luminous power following the spotlight convention used by Three.js.
     * @return Power in lumens.
     */
    [[nodiscard]] float Power() const noexcept {
        return intensity_ * std::numbers::pi_v<float>;
    }

    /**
     * @brief Set luminous power by updating the candela intensity.
     * @param lumens Desired emitted luminous power.
     */
    void SetPower(float lumens) noexcept {
        intensity_ = lumens / std::numbers::pi_v<float>;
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
     * @brief Luminous intensity. A zero-energy light can still supply a shadow mask.
     */
    float intensity_;

    /**
     * @brief Distance where illumination reaches zero. Zero permits any distance.
     */
    float distance_;

    /**
     * @brief Half-angle of the cone, in radians, limited to less than pi over two.
     */
    float angle_{std::numbers::pi_v<float> / 3};

    /**
     * @brief Fraction of the cone with a smooth falloff toward its outer edge.
     * @details Normal mode measures this fraction in angular radius. High quality
     * rasterization measures it in solid angle to preserve the feathered area.
     */
    float penumbra_{};

    /**
     * @brief Finite exponent of distance in the attenuation denominator.
     */
    float decay_;

    /**
     * @brief Shadow controls used when the scene and this light enable shadows.
     */
    LightShadow shadow_;
};

}  // namespace XOS::Nerion
#endif
